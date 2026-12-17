// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_stream_decoder_mt.c
/// \brief      Test lzma_stream_decoder_mt()
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"
#include "mythread.h"


#if defined(MYTHREAD_ENABLED) && defined(HAVE_ENCODER_LZMA2) \
		&& defined(HAVE_DECODER_LZMA2)
static void
fill_test_data(uint8_t *buf, size_t size, uint32_t seed)
{
	uint32_t x = seed;
	for (size_t i = 0; i < size; ++i) {
		if ((i & 63) < 32) {
			buf[i] = (uint8_t)((i * 5) & 0xFF);
		} else {
			x ^= x << 13;
			x ^= x >> 17;
			x ^= x << 5;
			buf[i] = (uint8_t)(x >> 24);
		}
	}
}


static uint8_t *
encode_blocks(const uint8_t *raw, size_t block_size, size_t block_count,
		uint32_t dict_size, size_t *out_size)
{
	lzma_options_lzma opt;
	assert_false(lzma_lzma_preset(&opt, 1));
	opt.dict_size = dict_size;

	const lzma_filter filters[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	const lzma_mt mt = {
		.flags = 0,
		.threads = 2,
		.block_size = block_size,
		.timeout = 0,
		.filters = filters,
		.check = LZMA_CHECK_CRC32,
	};

	const size_t total = block_size * block_count;
	const size_t cap = total + block_count * 1024 + 65536;
	uint8_t *comp = tuktest_malloc(cap);

	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_stream_encoder_mt(&strm, &mt), LZMA_OK);

	strm.next_in = raw;
	strm.avail_in = total;
	strm.next_out = comp;
	strm.avail_out = cap;
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	*out_size = (size_t)strm.total_out;
	lzma_end(&strm);
	return comp;
}


static uint8_t *
encode_blocks_diff_dict(const uint8_t *raw, size_t block_size,
		const uint32_t *dicts, size_t block_count,
		size_t *out_size, size_t *last_block_header_end)
{
	assert_uint(block_count, >=, 2);

	lzma_options_lzma opt;
	assert_false(lzma_lzma_preset(&opt, 1));
	opt.dict_size = dicts[0];

	const lzma_filter filters[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	const lzma_mt mt = {
		.flags = 0,
		.threads = 1,
		.block_size = block_size,
		.timeout = 0,
		.filters = filters,
		.check = LZMA_CHECK_CRC32,
	};

	const size_t cap = block_count * block_size + 65536;
	uint8_t *comp = tuktest_malloc(cap);

	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_stream_encoder_mt(&strm, &mt), LZMA_OK);

	strm.next_out = comp;
	strm.avail_out = cap;

	size_t prev_end = 0;
	for (size_t i = 0; i < block_count; ++i) {
		if (i > 0) {
			opt.dict_size = dicts[i];
			assert_lzma_ret(lzma_filters_update(&strm, filters),
					LZMA_OK);
		}

		strm.next_in = raw + i * block_size;
		strm.avail_in = block_size;
		const lzma_action action = (i + 1 < block_count)
				? LZMA_FULL_FLUSH : LZMA_FINISH;
		assert_lzma_ret(lzma_code(&strm, action), LZMA_STREAM_END);

		if (i + 1 < block_count)
			prev_end = (size_t)strm.total_out;
	}

	*out_size = (size_t)strm.total_out;
	lzma_end(&strm);

	if (last_block_header_end != NULL) {
		assert_uint(prev_end, <, *out_size);
		assert_uint(comp[prev_end], !=, 0);
		const size_t hdr_size = ((size_t)comp[prev_end] + 1) * 4;
		assert_uint(prev_end + hdr_size, <=, *out_size);
		*last_block_header_end = prev_end + hdr_size;
	}

	return comp;
}


// Before fixing SEQ_BLOCK_THR_RUN, returning LZMA_TIMED_OUT after copying
// the complete Block left coder->thr non-NULL and sequence at
// SEQ_BLOCK_THR_RUN. Re-entering lzma_code() then raced on coder->thr->in
// while the worker concurrently freed it and set thr->in = NULL.
static void
test_timeout_block_boundary(void)
{
	const size_t block_size = 512 * 1024;
	uint8_t *raw = tuktest_malloc(block_size);
	fill_test_data(raw, block_size, 0x3A5B7C9DU);

	size_t comp_size = 0;
	uint8_t *comp = encode_blocks(raw, block_size, 1,
			UINT32_C(1) << 20, &comp_size);

	// Compute the exact end offset of Block 1 from the Stream Footer's
	// Backward Size field (Index Size).
	assert_uint(comp_size, >, 2 * LZMA_STREAM_HEADER_SIZE);
	const uint32_t backward_field = read32le(comp + comp_size - 8);
	const size_t index_size = ((size_t)backward_field + 1) * 4;
	assert_uint(comp_size, >, LZMA_STREAM_HEADER_SIZE + index_size);
	const size_t block1_end = comp_size - LZMA_STREAM_HEADER_SIZE
			- index_size;

	uint8_t *out = tuktest_malloc(block_size);

	for (unsigned iter = 0; iter < 20; ++iter) {
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 2,
			.timeout = 1,
			.memlimit_threading = UINT64_MAX,
			.memlimit_stop = UINT64_MAX,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		// Feed up to the exact end of Block 1 with LZMA_FINISH so
		// that SEQ_BLOCK_THR_RUN fills thr->in completely and waits
		// with timeout=1 ms.
		strm.next_in = comp;
		strm.avail_in = block1_end;
		strm.next_out = out;
		strm.avail_out = block_size;

		lzma_ret ret = lzma_code(&strm, LZMA_FINISH);
		assert_true(ret == LZMA_OK || ret == LZMA_BUF_ERROR);

		while (ret == LZMA_OK) {
			strm.next_in = NULL;
			strm.avail_in = 0;
			strm.next_out = out + (size_t)strm.total_out;
			strm.avail_out = block_size - (size_t)strm.total_out;
			ret = lzma_code(&strm, LZMA_FINISH);
		}

		// Truncated right after Block 1 must end with LZMA_BUF_ERROR
		// after producing all bytes of Block 1.
		assert_lzma_ret(ret, LZMA_BUF_ERROR);
		assert_uint_eq(strm.total_out, block_size);
		assert_array_eq(raw, out, block_size);
		lzma_end(&strm);
	}

	// Verify that LZMA_FAIL_FAST detects truncation immediately when
	// LZMA_FINISH is passed at the exact end of Block 1.
	{
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = LZMA_FAIL_FAST,
			.threads = 2,
			.timeout = 1,
			.memlimit_threading = UINT64_MAX,
			.memlimit_stop = UINT64_MAX,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		strm.next_in = comp;
		strm.avail_in = block1_end;
		strm.next_out = out;
		strm.avail_out = block_size;
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_DATA_ERROR);
		lzma_end(&strm);
	}

	// Also test feeding Block 1 completely with LZMA_RUN, timing out,
	// and then feeding the remaining Index + Stream Footer cleanly.
	{
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 2,
			.timeout = 1,
			.memlimit_threading = UINT64_MAX,
			.memlimit_stop = UINT64_MAX,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		strm.next_in = comp;
		strm.avail_in = block1_end;
		strm.next_out = out;
		strm.avail_out = block_size;
		assert_lzma_ret(lzma_code(&strm, LZMA_RUN), LZMA_OK);
		assert_uint_eq(strm.avail_in, 0);

		// Poll once with empty input to exercise timeout after
		// Block 1 was completely transferred.
		strm.next_in = NULL;
		strm.avail_in = 0;
		strm.next_out = out + (size_t)strm.total_out;
		strm.avail_out = block_size - (size_t)strm.total_out;
		assert_lzma_ret(lzma_code(&strm, LZMA_RUN), LZMA_OK);

		// Provide the Index and Stream Footer and finish.
		strm.next_in = comp + block1_end;
		strm.avail_in = comp_size - block1_end;
		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			strm.next_out = out + (size_t)strm.total_out;
			strm.avail_out = block_size - (size_t)strm.total_out;
			ret = lzma_code(&strm, LZMA_FINISH);
		}
		assert_lzma_ret(ret, LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, block_size);
		assert_array_eq(raw, out, block_size);
		lzma_end(&strm);
	}
}


// Before updating thr->progress_in and thr->progress_out atomically with
// thr->outbuf->pos in worker_decoder(), lzma_get_progress() could observe
// progress_out < strm->total_out during partial output updates (and
// permanently after threads_stop()).
static void
test_partial_output_progress(void)
{
	const size_t block_size = 256 * 1024;
	const size_t total = 2 * block_size;
	uint8_t *raw = tuktest_malloc(total);
	fill_test_data(raw, total, 0x13579BDFU);

	size_t comp_size = 0;
	uint8_t *comp = encode_blocks(raw, block_size, 2,
			UINT32_C(1) << 20, &comp_size);
	uint8_t *out = tuktest_malloc(total);

	for (unsigned iter = 0; iter < 15; ++iter) {
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 2,
			.timeout = (iter & 1) ? 1 : 0,
			.memlimit_threading = UINT64_MAX,
			.memlimit_stop = UINT64_MAX,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		size_t in_off = 0;
		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			if (strm.avail_in == 0 && in_off < comp_size) {
				const size_t n = my_min(
						comp_size - in_off, 4096U);
				strm.next_in = comp + in_off;
				strm.avail_in = n;
				in_off += n;
			}

			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total - out_off, 4096U);

			const lzma_action action = in_off == comp_size
					? LZMA_FINISH : LZMA_RUN;
			ret = lzma_code(&strm, action);

			uint64_t progress_in = 0;
			uint64_t progress_out = 0;
			lzma_get_progress(&strm, &progress_in, &progress_out);
			assert_uint(progress_in, <=, strm.total_in);
			assert_uint(progress_out, >=, strm.total_out);
		}

		assert_lzma_ret(ret, LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, total);
		assert_array_eq(raw, out, total);
		lzma_end(&strm);
	}

	// Corrupt the second Block and decode with LZMA_FAIL_FAST so that
	// threads_stop() can stop Block 1's worker after partial updates.
	uint8_t *bad = tuktest_malloc(comp_size);
	memcpy(bad, comp, comp_size);
	bad[(comp_size * 3) / 4] ^= 0xFF;

	for (unsigned iter = 0; iter < 5; ++iter) {
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = LZMA_FAIL_FAST,
			.threads = 2,
			.timeout = 0,
			.memlimit_threading = UINT64_MAX,
			.memlimit_stop = UINT64_MAX,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		size_t in_off = 0;
		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			if (strm.avail_in == 0 && in_off < comp_size) {
				const size_t n = my_min(
						comp_size - in_off, 4096U);
				strm.next_in = bad + in_off;
				strm.avail_in = n;
				in_off += n;
			}

			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total - out_off, 4096U);

			const lzma_action action = in_off == comp_size
					? LZMA_FINISH : LZMA_RUN;
			ret = lzma_code(&strm, action);

			uint64_t progress_in = 0;
			uint64_t progress_out = 0;
			lzma_get_progress(&strm, &progress_in, &progress_out);
			assert_uint(progress_in, <=, strm.total_in);
			assert_uint(progress_out, >=, strm.total_out);
		}

		assert_lzma_ret(ret, LZMA_DATA_ERROR);
		lzma_end(&strm);
	}
}


// Lowering memlimit_stop via lzma_memlimit_set() must also clamp
// memlimit_threading so threaded allocations cannot bypass the hard limit.
static void
test_memlimit_lower_before_decode(void)
{
	const size_t block_size = 256 * 1024;
	const size_t block_count = 4;
	const size_t total = block_size * block_count;
	uint8_t *raw = tuktest_malloc(total);
	fill_test_data(raw, total, 0x2468ACE0U);

	// 2 MiB dictionary per Block: 4 threads need ~10 MiB, while one
	// thread or direct mode fits well under 4 MiB.
	size_t comp_size = 0;
	uint8_t *comp = encode_blocks(raw, block_size, block_count,
			UINT32_C(2) << 20, &comp_size);
	uint8_t *out = tuktest_malloc(total);

	lzma_stream strm = LZMA_STREAM_INIT;
	const lzma_mt mt = {
		.flags = 0,
		.threads = 4,
		.timeout = 0,
		.memlimit_threading = UINT64_C(64) << 20,
		.memlimit_stop = UINT64_C(64) << 20,
	};
	assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

	const uint64_t hard_limit = UINT64_C(4) << 20;
	assert_lzma_ret(lzma_memlimit_set(&strm, hard_limit), LZMA_OK);
	assert_uint_eq(lzma_memlimit_get(&strm), hard_limit);

	strm.next_in = comp;
	strm.avail_in = comp_size;

	lzma_ret ret = LZMA_OK;
	while (ret == LZMA_OK) {
		const size_t out_off = (size_t)strm.total_out;
		strm.next_out = out + out_off;
		strm.avail_out = my_min(total - out_off, 4096U);
		ret = lzma_code(&strm, LZMA_FINISH);
		assert_uint(lzma_memusage(&strm), <=, hard_limit);
	}

	assert_lzma_ret(ret, LZMA_STREAM_END);
	assert_uint_eq(strm.total_out, total);
	assert_array_eq(raw, out, total);
	lzma_end(&strm);
}


// Lowering memlimit_stop while a Block is paused in SEQ_BLOCK_THR_INIT or
// SEQ_BLOCK_DIRECT_INIT must re-check both memlimit_stop (returning
// LZMA_MEMLIMIT_ERROR cleanly and resuming once raised) and
// memlimit_threading (falling back to direct mode) without double-appending
// the Block to the Index hash.
static void
test_memlimit_lower_mid_stream(void)
{
	const size_t block_size = 128 * 1024;
	const size_t total3 = 3 * block_size;
	const size_t total2 = 2 * block_size;
	uint8_t *raw = tuktest_malloc(total3);
	fill_test_data(raw, total3, 0xCAFEBABEU);

	// 3-Block stream for Parts A & B: Blocks 1 & 2 use 64 KiB dict and
	// fill both outq slots (bufs_limit = 2 * threads = 2 for threads = 1)
	// while Block 1 is only partially drained, deterministically pausing
	// Block 3 (4 MiB dict) in SEQ_BLOCK_THR_INIT independent of thread
	// scheduling speed.
	const uint32_t dicts3[] = {
		UINT32_C(64) << 10,
		UINT32_C(64) << 10,
		UINT32_C(4) << 20,
	};
	size_t comp3_size = 0;
	size_t block3_body_off = 0;
	uint8_t *comp3 = encode_blocks_diff_dict(raw, block_size,
			dicts3, 3, &comp3_size, &block3_body_off);

	// 2-Block stream for Part C (SEQ_BLOCK_DIRECT_INIT waits until outq
	// is completely empty, so 1 small Block followed by 1 large Block is
	// already deterministic).
	const uint32_t dicts2[] = {
		UINT32_C(64) << 10,
		UINT32_C(4) << 20,
	};
	size_t comp2_size = 0;
	size_t block2_body_off = 0;
	uint8_t *comp2 = encode_blocks_diff_dict(raw, block_size,
			dicts2, 2, &comp2_size, &block2_body_off);

	uint8_t *out = tuktest_malloc(total3);

	// Part A: Lower memlimit_stop below Block 3's filter memory usage
	// while Block 3 is deterministically paused in SEQ_BLOCK_THR_INIT.
	{
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 1,
			.timeout = 0,
			.memlimit_threading = UINT64_C(64) << 20,
			.memlimit_stop = UINT64_C(64) << 20,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		strm.next_in = comp3;
		strm.avail_in = comp3_size;
		while (strm.total_in < block3_body_off) {
			const size_t out_off = (size_t)strm.total_out;
			assert_uint(out_off, <, block_size);
			strm.next_out = out + out_off;
			strm.avail_out = my_min(block_size - 1 - out_off,
					4096U);
			assert_uint(strm.avail_out, >, 0);
			assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
					LZMA_OK);
		}
		assert_uint_eq(strm.total_in, block3_body_off);
		assert_uint(strm.total_out, <, block_size);

		// Lower memlimit_stop to 1 MiB (enough for Blocks 1 & 2,
		// too low for Block 3's 4 MiB dictionary).
		const uint64_t low_limit = UINT64_C(1) << 20;
		assert_lzma_ret(lzma_memlimit_set(&strm, low_limit), LZMA_OK);

		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total3 - out_off, 4096U);
			ret = lzma_code(&strm, LZMA_FINISH);
		}

		// Blocks 1 & 2 must have been drained completely before
		// LZMA_MEMLIMIT_ERROR is returned for Block 3.
		assert_lzma_ret(ret, LZMA_MEMLIMIT_ERROR);
		assert_uint_eq(strm.total_out, 2 * block_size);

		const uint64_t needed = lzma_memusage(&strm);
		assert_uint(needed, >=, UINT64_C(4) << 20);
		assert_lzma_ret(lzma_memlimit_set(&strm, needed), LZMA_OK);

		ret = LZMA_OK;
		while (ret == LZMA_OK) {
			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total3 - out_off, 4096U);
			ret = lzma_code(&strm, LZMA_FINISH);
		}

		assert_lzma_ret(ret, LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, total3);
		assert_array_eq(raw, out, total3);
		lzma_end(&strm);
	}

	// Part B: Lower memlimit_stop while Block 3 is deterministically
	// paused in SEQ_BLOCK_THR_INIT to a value that fits Block 3's filter
	// chain in direct mode (~4.06 MiB) but not threaded mode (~4.25 MiB).
	{
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 1,
			.timeout = 0,
			.memlimit_threading = UINT64_C(64) << 20,
			.memlimit_stop = UINT64_C(64) << 20,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		strm.next_in = comp3;
		strm.avail_in = comp3_size;
		while (strm.total_in < block3_body_off) {
			const size_t out_off = (size_t)strm.total_out;
			assert_uint(out_off, <, block_size);
			strm.next_out = out + out_off;
			strm.avail_out = my_min(block_size - 1 - out_off,
					4096U);
			assert_uint(strm.avail_out, >, 0);
			assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
					LZMA_OK);
		}
		assert_uint_eq(strm.total_in, block3_body_off);
		assert_uint(strm.total_out, <, block_size);

		lzma_options_lzma opt3;
		assert_false(lzma_lzma_preset(&opt3, 1));
		opt3.dict_size = UINT32_C(4) << 20;
		const lzma_filter f3[] = {
			{ .id = LZMA_FILTER_LZMA2, .options = &opt3 },
			{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
		};
		const uint64_t direct_limit = lzma_raw_decoder_memusage(f3);
		assert_uint(direct_limit, !=, UINT64_MAX);
		assert_lzma_ret(lzma_memlimit_set(&strm, direct_limit),
				LZMA_OK);

		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total3 - out_off, 4096U);
			ret = lzma_code(&strm, LZMA_FINISH);
			assert_uint(lzma_memusage(&strm), <=, direct_limit);
		}

		assert_lzma_ret(ret, LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, total3);
		assert_array_eq(raw, out, total3);
		lzma_end(&strm);
	}

	// Part C: Lower memlimit_stop below Block 2's filter memory usage
	// while Block 2 is paused in SEQ_BLOCK_DIRECT_INIT (Block 1 runs in
	// threaded mode under memlimit_threading = 2 MiB, while Block 2's
	// 4 MiB dictionary forces SEQ_BLOCK_DIRECT_INIT).
	{
		lzma_stream strm = LZMA_STREAM_INIT;
		const lzma_mt mt = {
			.flags = 0,
			.threads = 1,
			.timeout = 0,
			.memlimit_threading = UINT64_C(2) << 20,
			.memlimit_stop = UINT64_C(64) << 20,
		};
		assert_lzma_ret(lzma_stream_decoder_mt(&strm, &mt), LZMA_OK);

		strm.next_in = comp2;
		strm.avail_in = comp2_size;
		while (strm.total_in < block2_body_off) {
			const size_t out_off = (size_t)strm.total_out;
			assert_uint(out_off, <, block_size);
			strm.next_out = out + out_off;
			strm.avail_out = my_min(block_size - 1 - out_off,
					4096U);
			assert_uint(strm.avail_out, >, 0);
			assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
					LZMA_OK);
		}
		assert_uint_eq(strm.total_in, block2_body_off);
		assert_uint(strm.total_out, <, block_size);

		const uint64_t low_limit = UINT64_C(1) << 20;
		assert_lzma_ret(lzma_memlimit_set(&strm, low_limit), LZMA_OK);

		lzma_ret ret = LZMA_OK;
		while (ret == LZMA_OK) {
			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total2 - out_off, 4096U);
			ret = lzma_code(&strm, LZMA_FINISH);
		}

		assert_lzma_ret(ret, LZMA_MEMLIMIT_ERROR);
		assert_uint_eq(strm.total_out, block_size);

		const uint64_t needed = lzma_memusage(&strm);
		assert_uint(needed, >=, UINT64_C(4) << 20);
		assert_lzma_ret(lzma_memlimit_set(&strm, needed), LZMA_OK);

		ret = LZMA_OK;
		while (ret == LZMA_OK) {
			const size_t out_off = (size_t)strm.total_out;
			strm.next_out = out + out_off;
			strm.avail_out = my_min(total2 - out_off, 4096U);
			ret = lzma_code(&strm, LZMA_FINISH);
		}

		assert_lzma_ret(ret, LZMA_STREAM_END);
		assert_uint_eq(strm.total_out, total2);
		assert_array_eq(raw, out, total2);
		lzma_end(&strm);
	}
}
#endif


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

#if !defined(MYTHREAD_ENABLED) || !defined(HAVE_ENCODER_LZMA2) \
		|| !defined(HAVE_DECODER_LZMA2)
	tuktest_early_skip("Threading or LZMA2 encoder/decoder support "
			"is disabled");
#else
	tuktest_run(test_timeout_block_boundary);
	tuktest_run(test_partial_output_progress);
	tuktest_run(test_memlimit_lower_before_decode);
	tuktest_run(test_memlimit_lower_mid_stream);
#endif

	return tuktest_end();
}
