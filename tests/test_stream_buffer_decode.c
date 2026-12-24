// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_stream_buffer_decode.c
/// \brief      Tests lzma_stream_buffer_decode()
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


// Uncompressed size of the test file
#define UNCOMP_SIZE 13

// Test file data and its compressed size
static uint8_t *xz_data;
static size_t xz_data_size;


static void
test_success(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support is disabled");
#else
	uint64_t memlimit = 1 << 20;

	size_t in_pos = 0;

	uint8_t out[UNCOMP_SIZE];
	size_t out_pos = 0;
	size_t out_size = sizeof(out);

	assert_lzma_ret(lzma_stream_buffer_decode(
			&memlimit, LZMA_CONCATENATED, NULL,
			xz_data, &in_pos, xz_data_size,
			out, &out_pos, out_size), LZMA_OK);
	assert_uint_eq(in_pos, xz_data_size);
	assert_uint_eq(out_pos, UNCOMP_SIZE);
#endif
}


static void
test_data_error(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support is disabled");
#else
	uint64_t memlimit = 1 << 20;

	size_t in_pos = 0;

	uint8_t out[UNCOMP_SIZE];
	size_t out_pos = 0;
	size_t out_size = sizeof(out);

	// This fails in 5.8.3 and older.
	assert_lzma_ret(lzma_stream_buffer_decode(
			&memlimit, LZMA_CONCATENATED, NULL,
			xz_data, &in_pos, xz_data_size - 1,
			out, &out_pos, out_size), LZMA_DATA_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);
#endif
}


static void
test_buf_error(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support is disabled");
#else
	uint64_t memlimit = 1 << 20;

	size_t in_pos = 0;

	uint8_t out[UNCOMP_SIZE - 1];
	size_t out_pos = 0;
	size_t out_size = sizeof(out);

	assert_lzma_ret(lzma_stream_buffer_decode(
			&memlimit, LZMA_CONCATENATED, NULL,
			xz_data, &in_pos, xz_data_size,
			out, &out_pos, out_size), LZMA_BUF_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);
#endif
}


static void
test_easy_encoder_memusage(void)
{
#ifndef HAVE_DECODERS
	assert_skip("Decoder support is disabled");
#else
	// Invalid preset. This fails with liblzma <= 5.8.4.
	assert_uint_eq(lzma_easy_decoder_memusage(7777), UINT64_MAX);

	uint64_t memusage = lzma_easy_decoder_memusage(
			6 | LZMA_PRESET_EXTREME);
	assert_uint(memusage, >, UINT64_C(8) << 20);
	assert_uint(memusage, <, UINT64_C(10) << 20);
#endif
}


static void
test_raw_buffer_decode_probe_error(void)
{
#if !defined(HAVE_ENCODER_LZMA1) || !defined(HAVE_DECODER_LZMA1) \
		|| !defined(HAVE_ENCODER_LZMA2) || !defined(HAVE_DECODER_LZMA2)
	assert_skip("LZMA1 or LZMA2 encoder/decoder support is disabled");
#else
	uint8_t plain[21];
	memset(plain, 'A', sizeof(plain));

	lzma_options_lzma opt;
	assert_false(lzma_lzma_preset(&opt, 0));

	// Corrupt raw LZMA2 chunk claiming uncompressed_size = 20 while the
	// LZMA payload encodes 21 bytes, with no trailing 0x00 end marker.
	// With out_size = 19, call 1 consumes all input and fills out[],
	// and the 1-byte probe emits byte 20 and returns LZMA_DATA_ERROR.
	const lzma_filter f_lzma2[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	uint8_t enc[256];
	size_t enc_len = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(f_lzma2, NULL,
			plain, sizeof(plain), enc, &enc_len, sizeof(enc)),
			LZMA_OK);
	assert_uint(enc_len, >=, 7);
	// LZMA2 chunk with dictionary reset + new properties; enc[2] holds
	// the low byte of (uncompressed_size - 1) == 20.
	assert_uint_eq(enc[0], 0xE0);
	assert_uint_eq(enc[2], 20);
	enc[2] = 19;

	uint8_t out[64];
	size_t in_pos = 0;
	size_t out_pos = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(f_lzma2, NULL,
			enc, &in_pos, enc_len - 1, out, &out_pos, 19),
			LZMA_DATA_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);

	// Same scenario with raw LZMA1EXT: encode 21 bytes without EOPM,
	// decode declaring ext_size = 20 with out_size = 19.
	lzma_options_lzma opt_ext = opt;
	lzma_set_ext_size(opt_ext, 20);
	opt_ext.ext_flags = 0;
	const lzma_filter f_ext[] = {
		{ .id = LZMA_FILTER_LZMA1EXT, .options = &opt_ext },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	size_t enc_ext_len = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(f_ext, NULL,
			plain, sizeof(plain), enc, &enc_ext_len, sizeof(enc)),
			LZMA_OK);

	in_pos = 0;
	out_pos = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(f_ext, NULL,
			enc, &in_pos, enc_ext_len, out, &out_pos, 19),
			LZMA_DATA_ERROR);
	assert_uint_eq(in_pos, 0);
	assert_uint_eq(out_pos, 0);

	// Valid exact-size decode of the same LZMA1EXT stream must succeed.
	lzma_set_ext_size(opt_ext, sizeof(plain));
	assert_lzma_ret(lzma_raw_buffer_decode(f_ext, NULL,
			enc, &in_pos, enc_ext_len, out, &out_pos,
			sizeof(plain)), LZMA_OK);
	assert_uint_eq(in_pos, enc_ext_len);
	assert_uint_eq(out_pos, sizeof(plain));
	assert_array_eq(out, plain, sizeof(plain));
#endif
}


static void
test_null_filter_options(void)
{
	lzma_stream strm = LZMA_STREAM_INIT;
	uint8_t out[16] = { 0 };
	size_t in_pos = 0;
	size_t out_pos = 0;

#ifdef HAVE_DECODER_LZMA2
	const lzma_filter f_lzma2_null[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	assert_lzma_ret(lzma_raw_decoder(&strm, f_lzma2_null),
			LZMA_PROG_ERROR);
	assert_lzma_ret(lzma_raw_buffer_decode(f_lzma2_null, NULL,
			xz_data, &in_pos, 1, out, &out_pos, sizeof(out)),
			LZMA_PROG_ERROR);
	assert_uint_eq(lzma_raw_decoder_memusage(f_lzma2_null), UINT64_MAX);
#endif

#ifdef HAVE_DECODER_LZMA1
	const lzma_filter f_lzma1_null[] = {
		{ .id = LZMA_FILTER_LZMA1, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	const lzma_filter f_lzma1ext_null[] = {
		{ .id = LZMA_FILTER_LZMA1EXT, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	assert_lzma_ret(lzma_raw_decoder(&strm, f_lzma1_null),
			LZMA_PROG_ERROR);
	assert_lzma_ret(lzma_raw_decoder(&strm, f_lzma1ext_null),
			LZMA_PROG_ERROR);
	assert_uint_eq(lzma_raw_decoder_memusage(f_lzma1_null), UINT64_MAX);
	assert_uint_eq(lzma_raw_decoder_memusage(f_lzma1ext_null), UINT64_MAX);
#endif

#ifdef HAVE_ENCODER_LZMA2
	const lzma_filter f_enc_lzma2_null[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	assert_uint_eq(lzma_raw_encoder_memusage(f_enc_lzma2_null),
			UINT64_MAX);
	assert_uint_eq(lzma_mt_block_size(f_enc_lzma2_null), UINT64_MAX);

	lzma_options_lzma opt_valid;
	assert_false(lzma_lzma_preset(&opt_valid, 0));
	const lzma_filter f_enc_lzma2_valid[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt_valid },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	assert_lzma_ret(lzma_stream_encoder(&strm, f_enc_lzma2_valid,
			LZMA_CHECK_NONE), LZMA_OK);
	assert_lzma_ret(lzma_filters_update(&strm, f_enc_lzma2_null),
			LZMA_OPTIONS_ERROR);
	lzma_end(&strm);
#endif

#ifdef HAVE_ENCODER_LZMA1
	const lzma_filter f_enc_lzma1_null[] = {
		{ .id = LZMA_FILTER_LZMA1, .options = NULL },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	assert_uint_eq(lzma_raw_encoder_memusage(f_enc_lzma1_null),
			UINT64_MAX);
#endif

	(void)strm;
	(void)out;
	(void)in_pos;
	(void)out_pos;
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

	xz_data = tuktest_file_from_srcdir("files/good-1-check-crc32.xz",
			&xz_data_size);

	tuktest_run(test_success);
	tuktest_run(test_data_error);
	tuktest_run(test_buf_error);
	tuktest_run(test_easy_encoder_memusage);
	tuktest_run(test_raw_buffer_decode_probe_error);
	tuktest_run(test_null_filter_options);

	return tuktest_end();
}
