// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_memlimit.c
/// \brief      Tests memory usage limit in decoders
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"
#include "mythread.h"


#define MEMLIMIT_TOO_LOW 1234U
#define MEMLIMIT_HIGH_ENOUGH (2U << 20)

// LZMA_MEMUSAGE_BASE is 32 KiB in src/liblzma/common/common.h.
// This limit is higher than the base but still too low.
#define MEMLIMIT_ABOVE_BASE 50000


static uint8_t *in;
static size_t in_size;

#ifdef HAVE_DECODERS
static uint8_t out[8192];

typedef struct {
	size_t live_allocs;
} alloc_counter;


static void *
counting_alloc(void *opaque, size_t nmemb, size_t size)
{
	alloc_counter *c = opaque;
	if (size != 0 && nmemb > SIZE_MAX / size)
		return NULL;

	void *ptr = malloc(nmemb * size);
	if (ptr != NULL)
		++c->live_allocs;

	return ptr;
}


static void
counting_free(void *opaque, void *ptr)
{
	if (ptr != NULL) {
		alloc_counter *c = opaque;
		assert_uint(c->live_allocs, >, 0);
		--c->live_allocs;
		free(ptr);
	}
}
#endif


static void
test_memlimit_stream_decoder(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_stream_decoder(&strm, MEMLIMIT_TOO_LOW, 0),
			LZMA_OK);

	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);

	assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_TOO_LOW);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_TOO_LOW + 1),
			LZMA_MEMLIMIT_ERROR);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_HIGH_ENOUGH),
			LZMA_OK);

	// This fails before commit 660739f99ab211edec4071de98889fb32ed04e98
	// (liblzma <= 5.2.6, liblzma <= 5.3.3alpha). It was fixed in 5.2.7.
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	lzma_end(&strm);
#endif
}


static void
test_memlimit_stream_decoder_mt(void)
{
#ifndef MYTHREAD_ENABLED
	assert_skip("Threading support disabled");
#elif !defined(HAVE_DECODERS)
	assert_skip("Decoder support disabled");
#else
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_stream_decoder_mt(&strm, NULL), LZMA_PROG_ERROR);

	lzma_mt mt = {
		.flags = 0,
		.threads = 1,
		.timeout = 0,
		.memlimit_threading = 0,
		.memlimit_stop = MEMLIMIT_TOO_LOW,
	};

	assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);

	assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_TOO_LOW);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_TOO_LOW + 1),
			LZMA_MEMLIMIT_ERROR);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_HIGH_ENOUGH),
			LZMA_OK);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	lzma_end(&strm);

	// Test that lzma_memusage() and lzma_memlimit_set() account for the
	// next Block's filter chain memory usage. This fails before the commit
	// "liblzma: mt dec: Fix lzma_memusage() after LZMA_MEMLIMIT_ERROR".
	mt.memlimit_stop = MEMLIMIT_ABOVE_BASE;
	assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);

	const uint64_t memusage = lzma_memusage(&strm);
	assert_uint(memusage, >, MEMLIMIT_ABOVE_BASE);
	assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_ABOVE_BASE);
	assert_lzma_ret(lzma_memlimit_set(&strm, memusage - 1),
			LZMA_MEMLIMIT_ERROR);
	assert_lzma_ret(lzma_memlimit_set(&strm, memusage), LZMA_OK);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	lzma_end(&strm);

#ifdef HAVE_ENCODERS
	if (lzma_filter_encoder_is_supported(LZMA_FILTER_LZMA2)) {
		// Reinitializing lzma_stream_decoder_mt() with a lower limit
		// must clear cached outq buffers so lzma_memusage() stays
		// within the new limit and lzma_memlimit_set() works on a
		// subsequent smaller stream.
		const size_t raw_size = 128U << 10;
		uint8_t *raw = tuktest_malloc(raw_size);
		for (size_t i = 0; i < raw_size; ++i)
			raw[i] = (uint8_t)(i & 0xFF);

		const size_t enc_cap = raw_size + 4096;
		uint8_t *enc = tuktest_malloc(enc_cap);
		size_t enc_size = 0;

		lzma_options_lzma opt_lzma2;
		assert_false(lzma_lzma_preset(&opt_lzma2, 0));
		opt_lzma2.dict_size = LZMA_DICT_SIZE_MIN;
		const lzma_filter enc_filters[2] = {
			{ LZMA_FILTER_LZMA2, &opt_lzma2 },
			{ LZMA_VLI_UNKNOWN, NULL },
		};

		lzma_mt enc_mt = {
			.flags = 0,
			.threads = 2,
			.block_size = 64U << 10,
			.timeout = 0,
			.filters = enc_filters,
			.check = LZMA_CHECK_CRC32,
		};

		lzma_stream enc_strm = LZMA_STREAM_INIT;
		assert_lzma_ret(lzma_stream_encoder_mt(&enc_strm, &enc_mt),
				LZMA_OK);
		enc_strm.next_in = raw;
		enc_strm.avail_in = raw_size;
		enc_strm.next_out = enc;
		enc_strm.avail_out = enc_cap;
		assert_lzma_ret(lzma_code(&enc_strm, LZMA_FINISH),
				LZMA_STREAM_END);
		enc_size = enc_strm.total_out;
		lzma_end(&enc_strm);

		uint8_t *dec = tuktest_malloc(raw_size);
		lzma_mt dec_mt = {
			.flags = 0,
			.threads = 2,
			.timeout = 0,
			.memlimit_threading = 16U << 20,
			.memlimit_stop = 16U << 20,
		};

		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &dec_mt),
				LZMA_OK);
		strm.next_in = enc;
		strm.avail_in = enc_size;
		strm.next_out = dec;
		strm.avail_out = raw_size;
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, raw_size);
		assert_array_eq(raw, dec, raw_size);

		// Threaded decode cached at least one 64 KiB output buffer.
		assert_uint(lzma_memusage(&strm), >, MEMLIMIT_ABOVE_BASE);

		// Reinitialize the same stream with a lower limit.
		dec_mt.memlimit_threading = 0;
		dec_mt.memlimit_stop = MEMLIMIT_ABOVE_BASE;
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &dec_mt),
				LZMA_OK);
		assert_uint(lzma_memusage(&strm), <=, MEMLIMIT_ABOVE_BASE);
		assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_ABOVE_BASE);
		assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_ABOVE_BASE),
				LZMA_OK);

		// Decode a smaller stream after lowering the limit.
		strm.next_in = in;
		strm.avail_in = in_size;
		strm.next_out = out;
		strm.avail_out = sizeof(out);
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_MEMLIMIT_ERROR);
		const uint64_t needed = lzma_memusage(&strm);
		assert_uint(needed, >, MEMLIMIT_ABOVE_BASE);
		assert_lzma_ret(lzma_memlimit_set(&strm, needed), LZMA_OK);
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_STREAM_END);

		// Exercise LZMA_FAIL_FAST SEQ_ERROR path while worker 1 is
		// active by corrupting Block 2's Block Header CRC32.
		lzma_stream_flags sf;
		assert_uint(enc_size, >, 2 * LZMA_STREAM_HEADER_SIZE);
		assert_lzma_ret(lzma_stream_footer_decode(&sf,
				enc + enc_size - LZMA_STREAM_HEADER_SIZE),
				LZMA_OK);
		size_t idx_pos = enc_size - LZMA_STREAM_HEADER_SIZE
				- (size_t)(sf.backward_size);
		uint64_t idx_memlimit = MEMLIMIT_HIGH_ENOUGH;
		lzma_index *enc_idx = NULL;
		assert_lzma_ret(lzma_index_buffer_decode(&enc_idx,
				&idx_memlimit, NULL, enc, &idx_pos, enc_size),
				LZMA_OK);
		lzma_index_iter iter;
		lzma_index_iter_init(&iter, enc_idx);
		assert_false(lzma_index_iter_next(&iter,
				LZMA_INDEX_ITER_BLOCK));
		assert_false(lzma_index_iter_next(&iter,
				LZMA_INDEX_ITER_BLOCK));
		const size_t blk2_off
				= (size_t)(iter.block.compressed_file_offset);
		lzma_index_end(enc_idx, NULL);

		assert_uint(blk2_off, <, enc_size);
		const uint32_t blk2_hdr_size
				= lzma_block_header_size_decode(enc[blk2_off]);
		assert_uint(blk2_hdr_size, >=, LZMA_BLOCK_HEADER_SIZE_MIN);
		assert_uint(blk2_off + blk2_hdr_size, <=, enc_size);
		enc[blk2_off + blk2_hdr_size - 1] ^= 0xFF;

		dec_mt.flags = LZMA_FAIL_FAST;
		dec_mt.memlimit_threading = 16U << 20;
		dec_mt.memlimit_stop = 16U << 20;
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &dec_mt),
				LZMA_OK);
		strm.next_in = enc;
		strm.avail_in = enc_size;
		strm.next_out = dec;
		strm.avail_out = raw_size;
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_DATA_ERROR);

		lzma_end(&strm);
	}
#endif
#endif
}


static void
test_memlimit_alone_decoder(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	size_t alone_size;
	uint8_t *alone_buf = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma", &alone_size);

	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT_TOO_LOW), LZMA_OK);

	strm.next_in = alone_buf;
	strm.avail_in = alone_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);

	assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_TOO_LOW);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_TOO_LOW + 1),
			LZMA_MEMLIMIT_ERROR);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_HIGH_ENOUGH),
			LZMA_OK);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	lzma_end(&strm);
#endif
}


static void
test_memlimit_auto_decoder(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_auto_decoder(&strm, MEMLIMIT_TOO_LOW, 0),
			LZMA_OK);

	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);

	assert_uint_eq(lzma_memlimit_get(&strm), MEMLIMIT_TOO_LOW);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_TOO_LOW + 1),
			LZMA_MEMLIMIT_ERROR);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_HIGH_ENOUGH),
			LZMA_OK);

	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	lzma_end(&strm);
#endif
}


static void
test_memlimit_reinit_after_error(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	lzma_stream strm = LZMA_STREAM_INIT;

	// 1. lzma_stream_decoder(): rejected memusage must not persist after
	// reinitialization with a higher memlimit.
	assert_lzma_ret(lzma_stream_decoder(&strm, MEMLIMIT_TOO_LOW, 0),
			LZMA_OK);
	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);
	const uint64_t xz_needed = lzma_memusage(&strm);
	assert_uint(xz_needed, >, MEMLIMIT_ABOVE_BASE);

	assert_lzma_ret(lzma_stream_decoder(&strm, MEMLIMIT_HIGH_ENOUGH, 0),
			LZMA_OK);
	assert_uint(lzma_memusage(&strm), <=, MEMLIMIT_ABOVE_BASE);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_ABOVE_BASE),
			LZMA_OK);
	lzma_end(&strm);

	// 2. lzma_alone_decoder(): same invariant after LZMA_MEMLIMIT_ERROR.
	size_t alone_size;
	uint8_t *alone_buf = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma", &alone_size);
	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT_TOO_LOW), LZMA_OK);
	strm.next_in = alone_buf;
	strm.avail_in = alone_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);
	assert_uint(lzma_memusage(&strm), >, MEMLIMIT_ABOVE_BASE);

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT_HIGH_ENOUGH),
			LZMA_OK);
	assert_uint(lzma_memusage(&strm), <=, MEMLIMIT_ABOVE_BASE);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_ABOVE_BASE),
			LZMA_OK);
	lzma_end(&strm);

#ifdef HAVE_LZIP_DECODER
	// 3. lzma_lzip_decoder(): same invariant after LZMA_MEMLIMIT_ERROR.
	size_t lzip_size;
	uint8_t *lzip_buf = tuktest_file_from_srcdir(
			"files/good-1-v1.lz", &lzip_size);
	assert_lzma_ret(lzma_lzip_decoder(&strm, MEMLIMIT_TOO_LOW, 0),
			LZMA_OK);
	strm.next_in = lzip_buf;
	strm.avail_in = lzip_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);
	assert_uint(lzma_memusage(&strm), >, MEMLIMIT_ABOVE_BASE);

	assert_lzma_ret(lzma_lzip_decoder(&strm, MEMLIMIT_HIGH_ENOUGH, 0),
			LZMA_OK);
	assert_uint(lzma_memusage(&strm), <=, MEMLIMIT_ABOVE_BASE);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_ABOVE_BASE),
			LZMA_OK);
	lzma_end(&strm);
#endif

	// 4. lzma_auto_decoder(): same invariant after LZMA_MEMLIMIT_ERROR.
	assert_lzma_ret(lzma_auto_decoder(&strm, MEMLIMIT_TOO_LOW, 0),
			LZMA_OK);
	strm.next_in = in;
	strm.avail_in = in_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEMLIMIT_ERROR);
	assert_uint(lzma_memusage(&strm), >, MEMLIMIT_ABOVE_BASE);

	assert_lzma_ret(lzma_auto_decoder(&strm, MEMLIMIT_HIGH_ENOUGH, 0),
			LZMA_OK);
	assert_uint(lzma_memusage(&strm), <=, MEMLIMIT_ABOVE_BASE);
	assert_lzma_ret(lzma_memlimit_set(&strm, MEMLIMIT_ABOVE_BASE),
			LZMA_OK);
	lzma_end(&strm);
#endif
}


static void
test_memlimit_file_info_reinit(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support disabled");
#else
	alloc_counter counter = { 0 };
	const lzma_allocator alloc = {
		.alloc = &counting_alloc,
		.free = &counting_free,
		.opaque = &counter,
	};

	lzma_stream strm = LZMA_STREAM_INIT;
	strm.allocator = &alloc;

	lzma_index *idx = NULL;
	assert_lzma_ret(lzma_file_info_decoder(&strm, &idx,
			MEMLIMIT_TOO_LOW, in_size), LZMA_OK);
	const size_t base_allocs = counter.live_allocs;

	// Run until SEQ_INDEX_DECODE hits LZMA_MEMLIMIT_ERROR. At that point
	// coder->index_decoder and its internal lzma_index are allocated
	// while *dest_index is still NULL.
	size_t pos = 0;
	lzma_ret ret;
	do {
		strm.next_in = in + pos;
		strm.avail_in = in_size - pos;
		ret = lzma_code(&strm, LZMA_RUN);
		if (ret == LZMA_SEEK_NEEDED) {
			pos = (size_t)(strm.seek_pos);
			assert_uint(pos, <, in_size);
		}
	} while (ret == LZMA_OK || ret == LZMA_SEEK_NEEDED);

	assert_lzma_ret(ret, LZMA_MEMLIMIT_ERROR);
	assert_true(idx == NULL);
	assert_uint(counter.live_allocs, >, base_allocs);

	// Reinitializing must immediately free coder->index_decoder and its
	// internal partial lzma_index.
	assert_lzma_ret(lzma_file_info_decoder(&strm, &idx,
			MEMLIMIT_TOO_LOW, in_size), LZMA_OK);
	assert_uint_eq(counter.live_allocs, base_allocs);

	// Positive check: full file_info decode succeeds after reinit.
	assert_lzma_ret(lzma_file_info_decoder(&strm, &idx,
			MEMLIMIT_HIGH_ENOUGH, in_size), LZMA_OK);
	pos = 0;
	do {
		strm.next_in = in + pos;
		strm.avail_in = in_size - pos;
		ret = lzma_code(&strm, LZMA_RUN);
		if (ret == LZMA_SEEK_NEEDED) {
			pos = (size_t)(strm.seek_pos);
			assert_uint(pos, <, in_size);
		}
	} while (ret == LZMA_OK || ret == LZMA_SEEK_NEEDED);

	assert_lzma_ret(ret, LZMA_STREAM_END);
	assert_true(idx != NULL);

	lzma_index_end(idx, &alloc);
	lzma_end(&strm);
	assert_uint_eq(counter.live_allocs, 0);
#endif
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

	in = tuktest_file_from_srcdir("files/good-1-check-crc32.xz", &in_size);

	tuktest_run(test_memlimit_stream_decoder);
	tuktest_run(test_memlimit_stream_decoder_mt);
	tuktest_run(test_memlimit_alone_decoder);
	tuktest_run(test_memlimit_auto_decoder);
	tuktest_run(test_memlimit_reinit_after_error);
	tuktest_run(test_memlimit_file_info_reinit);

	return tuktest_end();
}
