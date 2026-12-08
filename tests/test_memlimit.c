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
