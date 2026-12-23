// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_alone_decoder.c
/// \brief      Test lzma_alone_decoder()
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


#define MEMLIMIT (16U << 20)
#define TOO_BIG_ALLOC (1U << 20)


#ifdef HAVE_DECODERS
static void *
my_alloc(void *opaque, size_t nmemb, size_t size)
{
	(void)opaque;
	(void)nmemb;

	if (size >= TOO_BIG_ALLOC)
		return NULL;

	return malloc(size);
}


static lzma_allocator my_allocator = { &my_alloc, NULL, NULL };


static void
test_reuse_after_failure(void)
{
	// 4 KiB dictionary
	size_t small_dict_size;
	uint8_t *small_dict = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma",
			&small_dict_size);

	// 8 MiB dictionary
	size_t big_dict_size;
	uint8_t *big_dict = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma",
			&big_dict_size);
	big_dict[2] = 0x00;
	big_dict[3] = 0x80;

	uint8_t out[256];

	lzma_stream strm = LZMA_STREAM_INIT;
	strm.allocator = &my_allocator;

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	strm.next_in = small_dict;
	strm.avail_in = small_dict_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	strm.next_in = big_dict;
	strm.avail_in = big_dict_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_MEM_ERROR);

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	strm.next_in = small_dict;
	strm.avail_in = small_dict_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	lzma_end(&strm);
}


static void
test_auto_decoder_dict_zero(void)
{
	// All-zero input has valid properties byte (0x00) and dict_size == 0.
	// In picky mode (used by lzma_auto_decoder()), dict_size == 0 must
	// be rejected with LZMA_FORMAT_ERROR instead of wrapping 0 - 1 to
	// UINT32_MAX and accepting the input as a valid empty .lzma stream.
	uint8_t zeros[64];
	memset(zeros, 0, sizeof(zeros));

	uint8_t out[64];
	lzma_stream strm = LZMA_STREAM_INIT;

	const uint32_t flag_sets[] = { 0, LZMA_CONCATENATED };
	for (size_t f = 0; f < ARRAY_SIZE(flag_sets); ++f) {
		assert_lzma_ret(lzma_auto_decoder(
				&strm, MEMLIMIT, flag_sets[f]), LZMA_OK);
		strm.next_in = zeros;
		strm.avail_in = sizeof(zeros);
		strm.next_out = out;
		strm.avail_out = sizeof(out);
		assert_lzma_ret(lzma_code(&strm, LZMA_FINISH),
				LZMA_FORMAT_ERROR);

		// Also verify one byte at a time.
		assert_lzma_ret(lzma_auto_decoder(
				&strm, MEMLIMIT, flag_sets[f]), LZMA_OK);
		lzma_ret ret = LZMA_OK;
		for (size_t i = 0; i < sizeof(zeros) && ret == LZMA_OK; ++i) {
			strm.next_in = zeros + i;
			strm.avail_in = 1;
			strm.next_out = out;
			strm.avail_out = sizeof(out);
			ret = lzma_code(&strm, LZMA_RUN);
		}
		assert_lzma_ret(ret, LZMA_FORMAT_ERROR);
	}

	// Non-zero properties (0x5D) with dict_size == 0 and unknown
	// uncompressed size must also be rejected with LZMA_FORMAT_ERROR.
	uint8_t hdr_zero_dict[18];
	memset(hdr_zero_dict, 0, sizeof(hdr_zero_dict));
	hdr_zero_dict[0] = 0x5D;
	memset(hdr_zero_dict + 5, 0xFF, 8);

	assert_lzma_ret(lzma_auto_decoder(&strm, MEMLIMIT, 0), LZMA_OK);
	strm.next_in = hdr_zero_dict;
	strm.avail_in = sizeof(hdr_zero_dict);
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_RUN), LZMA_FORMAT_ERROR);

	// Non-picky lzma_alone_decoder() must still accept dict_size == 0
	// for backwards compatibility with legacy .lzma streams.
	size_t file_size;
	uint8_t *data = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma",
			&file_size);
	data[1] = 0;
	data[2] = 0;
	data[3] = 0;
	data[4] = 0;

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	strm.next_in = data;
	strm.avail_in = file_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	lzma_end(&strm);
}


static void
test_auto_decoder_concatenated(void)
{
	size_t file_size;
	uint8_t *data = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma",
			&file_size);

	uint8_t out[256];
	lzma_stream strm = LZMA_STREAM_INIT;

	// With LZMA_CONCATENATED on .lzma, LZMA_RUN must wait for LZMA_FINISH.
	assert_lzma_ret(lzma_auto_decoder(
			&strm, MEMLIMIT, LZMA_CONCATENATED), LZMA_OK);
	strm.next_in = data;
	strm.avail_in = file_size;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_RUN), LZMA_OK);
	assert_uint_eq(strm.avail_in, 0);

	strm.next_in = NULL;
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);

	// Trailing garbage after .lzma with LZMA_CONCATENATED must fail
	// with LZMA_DATA_ERROR.
	uint8_t *with_trail = tuktest_malloc(file_size + 4);
	memcpy(with_trail, data, file_size);
	memset(with_trail + file_size, 0xAA, 4);

	assert_lzma_ret(lzma_auto_decoder(
			&strm, MEMLIMIT, LZMA_CONCATENATED), LZMA_OK);
	strm.next_in = with_trail;
	strm.avail_in = file_size + 4;
	strm.next_out = out;
	strm.avail_out = sizeof(out);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_DATA_ERROR);

	lzma_end(&strm);
}


static void
drain_with_null_in(lzma_stream *strm, const uint8_t *in, size_t in_size,
		const uint8_t *expected, size_t expected_size)
{
	uint8_t out[4096];
	assert_uint(expected_size, <=, sizeof(out));
	assert_uint(expected_size, >, 2);

	strm->next_in = in;
	strm->avail_in = in_size;
	strm->next_out = out;
	strm->avail_out = 1;

	// First call initializes the range decoder and outputs 1 byte.
	lzma_ret ret = lzma_code(strm, LZMA_RUN);
	assert_lzma_ret(ret, LZMA_OK);
	assert_uint_eq(strm->total_out, 1);

	// Explicitly invoke lzma_code() with next_in == NULL and
	// avail_in == 0 while buffered match bytes can still be drained
	// (or while waiting for more input). This exercises rc_to_local()
	// and rc_from_local() with a NULL input pointer.
	const uint8_t *saved_in = strm->next_in;
	size_t saved_avail = strm->avail_in;

	strm->next_in = NULL;
	strm->avail_in = 0;
	strm->avail_out = 1;
	ret = lzma_code(strm, LZMA_RUN);
	assert_true(ret == LZMA_OK || ret == LZMA_STREAM_END);

	// Restore remaining input and drain 1 byte at a time, switching to
	// next_in == NULL whenever avail_in reaches 0.
	strm->next_in = saved_avail > 0 ? saved_in : NULL;
	strm->avail_in = saved_avail;

	while (ret == LZMA_OK) {
		if (strm->avail_in == 0)
			strm->next_in = NULL;

		const size_t left = sizeof(out) - (size_t)strm->total_out;
		strm->avail_out = left > 0 ? 1 : 0;
		ret = lzma_code(strm, strm->avail_in == 0
				? LZMA_FINISH : LZMA_RUN);
	}

	assert_lzma_ret(ret, LZMA_STREAM_END);
	assert_uint_eq(strm->total_out, expected_size);
	assert_array_eq(out, expected, expected_size);
}


static void
test_null_in_drain(void)
{
	uint8_t expected[4096];
	lzma_stream strm = LZMA_STREAM_INIT;

	// 1. LZMA_Alone with EOPM via lzma_alone_decoder()
	size_t file_size;
	uint8_t *data = tuktest_file_from_srcdir(
			"files/good-unknown_size-with_eopm.lzma",
			&file_size);
	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	strm.next_in = data;
	strm.avail_in = file_size;
	strm.next_out = expected;
	strm.avail_out = sizeof(expected);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t alone_out_size = (size_t)strm.total_out;

	assert_lzma_ret(lzma_alone_decoder(&strm, MEMLIMIT), LZMA_OK);
	drain_with_null_in(&strm, data, file_size, expected, alone_out_size);

	// 2. LZMA_Alone with known size (no EOPM) via lzma_auto_decoder()
	data = tuktest_file_from_srcdir(
			"files/good-known_size-without_eopm.lzma",
			&file_size);
	assert_lzma_ret(lzma_auto_decoder(&strm, MEMLIMIT, 0), LZMA_OK);
	drain_with_null_in(&strm, data, file_size, expected, alone_out_size);

#ifdef HAVE_DECODER_LZMA2
	// 3. .xz (LZMA2) via lzma_stream_decoder()
	data = tuktest_file_from_srcdir("files/good-1-lzma2-1.xz",
			&file_size);
	assert_lzma_ret(lzma_stream_decoder(&strm, MEMLIMIT, 0), LZMA_OK);
	strm.next_in = data;
	strm.avail_in = file_size;
	strm.next_out = expected;
	strm.avail_out = sizeof(expected);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t xz_out_size = (size_t)strm.total_out;

	assert_lzma_ret(lzma_stream_decoder(&strm, MEMLIMIT, 0), LZMA_OK);
	drain_with_null_in(&strm, data, file_size, expected, xz_out_size);
#endif

	lzma_end(&strm);
}
#endif


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

#ifndef HAVE_DECODERS
	tuktest_early_skip("Decoder support is disabled");
#else
	tuktest_run(test_reuse_after_failure);
	tuktest_run(test_auto_decoder_dict_zero);
	tuktest_run(test_auto_decoder_concatenated);
	tuktest_run(test_null_in_drain);
#endif

	return tuktest_end();
}
