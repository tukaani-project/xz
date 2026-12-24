// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_stream_buffer_encode.c
/// \brief      Test single-call .xz encoding
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


/// LZMA2 preset to use
#define PRESET 1

/// Memory usage limit for decompression
#define MEMLIMIT (2U << 20)


#ifdef HAVE_ENCODERS
/// Compressible data (also with delta:dist=1)
static const uint8_t compressible[]
		= { 1, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 4 };

// Incompressible data (also with delta:dist=1)
static const uint8_t incompressible[] = { 1, 3, 7 };
#endif


static void
test_stream_buffer_bound(void)
{
#ifndef HAVE_ENCODERS
	assert_skip("Encoder support is disabled");
#else
	size_t bound;

	bound = lzma_stream_buffer_bound(0);
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(bound, <, 222);

	bound = lzma_stream_buffer_bound(123);
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE + 123);
	assert_uint(bound, <, 333);

	bound = lzma_stream_buffer_bound(SIZE_MAX - 123);
	assert_uint_eq(bound, 0);

	bound = lzma_stream_buffer_bound(SIZE_MAX);
	assert_uint_eq(bound, 0);
#endif
}


static void
test_easy_encoder_memusage(void)
{
#ifndef HAVE_ENCODERS
	assert_skip("Encoder support is disabled");
#else
	// Invalid preset. This fails with liblzma <= 5.8.4.
	assert_uint_eq(lzma_easy_encoder_memusage(7777), UINT64_MAX);

	uint64_t memusage = lzma_easy_encoder_memusage(
			6 | LZMA_PRESET_EXTREME);
	assert_uint(memusage, >, UINT64_C(80) << 20);
	assert_uint(memusage, <, UINT64_C(110) << 20);
#endif
}


#ifdef HAVE_ENCODERS
static void
decompress_and_compare(const uint8_t *in, size_t in_size,
		const uint8_t *uncomp, size_t uncomp_size)
{
#ifndef HAVE_DECODERS
	(void)in;
	(void)in_size;
	(void)uncomp;
	(void)uncomp_size;
#else
	uint8_t out[512] = { 0 };
	assert_uint(uncomp_size, <=, sizeof(out));

	uint64_t memlimit = MEMLIMIT;
	size_t in_pos = 0;
	size_t out_pos = 0;
	assert_lzma_ret(lzma_stream_buffer_decode(&memlimit, 0, NULL,
			in, &in_pos, in_size, out, &out_pos, sizeof(out)),
			LZMA_OK);
	assert_uint_eq(in_pos, in_size);
	assert_uint_eq(out_pos, uncomp_size);
	assert_array_eq(out, uncomp, uncomp_size);
#endif
}
#endif


static void
test_easy_buffer_encode(void)
{
#ifndef HAVE_ENCODERS
	assert_skip("Encoder support is disabled");
#else
	uint8_t out[512] = { 0 };
	size_t out_pos;
	size_t bound;

	// Test with compressible data.
	bound = lzma_stream_buffer_bound(sizeof(compressible));
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(bound, <, sizeof(out));
	out_pos = 0;
	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			compressible, sizeof(compressible),
			out, &out_pos, bound), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	// It's compressible, thus <.
	assert_uint(out_pos, <, bound);
	decompress_and_compare(out, out_pos,
			compressible, sizeof(compressible));

	// Test with incompressible data.
	bound = lzma_stream_buffer_bound(sizeof(incompressible));
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(bound, <, sizeof(out));
	out_pos = 0;
	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(out_pos, <=, bound);
	decompress_and_compare(out, out_pos,
			incompressible, sizeof(incompressible));

	// Test with too little output space.
	bound = out_pos;
	out_pos = 1;
	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_BUF_ERROR);
	assert_uint_eq(out_pos, 1);

	// Test with unsupported or invalid arguments.
	assert_lzma_ret(lzma_easy_buffer_encode(
			555, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 1);

	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, INVALID_LZMA_CHECK_ID, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 1);

	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, (lzma_check)15, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_UNSUPPORTED_CHECK);
	assert_uint_eq(out_pos, 1);

	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			NULL, sizeof(incompressible),
			out, &out_pos, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 1);

	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			NULL, &out_pos, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 1);

	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, NULL, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 1);

	out_pos = bound + 1;
	assert_lzma_ret(lzma_easy_buffer_encode(
			PRESET, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, bound + 1);
#endif
}


static void
test_stream_buffer_encode(void)
{
#if !defined(HAVE_ENCODER_DELTA) || !defined(HAVE_DECODER_DELTA)
	assert_skip("Delta encoder or decoder support is disabled");
#else
	uint8_t out[512] = { 0 };
	size_t out_pos;
	size_t bound;

	lzma_options_delta opt_delta = { .dist = 1 };
	lzma_options_lzma opt_lzma2;
	assert_uint_eq(lzma_lzma_preset(&opt_lzma2, PRESET), false);
	lzma_filter filters[] = {
		{ LZMA_FILTER_DELTA, &opt_delta },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL }
	};

	// Test with compressible data.
	bound = lzma_stream_buffer_bound(sizeof(compressible));
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(bound, <, sizeof(out));
	out_pos = 0;
	assert_lzma_ret(lzma_stream_buffer_encode(
			filters, LZMA_CHECK_CRC32, NULL,
			compressible, sizeof(compressible),
			out, &out_pos, bound), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	// It's compressible even with the Delta filter, thus <.
	assert_uint(out_pos, <, bound);
	decompress_and_compare(out, out_pos,
			compressible, sizeof(compressible));

	// Test with incompressible data.
	bound = lzma_stream_buffer_bound(sizeof(incompressible));
	assert_uint(bound, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(bound, <, sizeof(out));
	out_pos = 0;
	assert_lzma_ret(lzma_stream_buffer_encode(
			filters, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	assert_uint(out_pos, <=, bound);
	decompress_and_compare(out, out_pos,
			incompressible, sizeof(incompressible));

	// Test with too little output space.
	bound = out_pos;
	out_pos = 1;
	assert_lzma_ret(lzma_stream_buffer_encode(
			filters, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_BUF_ERROR);
	assert_uint_eq(out_pos, 1);

	// Test with unsupported or invalid arguments.
	assert_lzma_ret(lzma_stream_buffer_encode(
			NULL, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 1);

	filters[0].id = 5555;
	assert_lzma_ret(lzma_stream_buffer_encode(
			filters, LZMA_CHECK_CRC32, NULL,
			incompressible, sizeof(incompressible),
			out, &out_pos, bound), LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 1);
#endif
}


static void
test_stream_buffer_encode_empty(void)
{
#ifndef HAVE_ENCODER_LZMA2
	assert_skip("LZMA2 encoder support is disabled");
#else
	uint8_t out[128] = { 0 };
	size_t out_pos = 0;

	lzma_options_lzma opt_lzma2;
	assert_false(lzma_lzma_preset(&opt_lzma2, PRESET));

	lzma_filter valid_filters[] = {
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL },
	};

	// Valid filters with empty input (both NULL and non-NULL in).
	assert_lzma_ret(lzma_stream_buffer_encode(
			valid_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	decompress_and_compare(out, out_pos, compressible, 0);

	out_pos = 0;
	assert_lzma_ret(lzma_stream_buffer_encode(
			valid_filters, LZMA_CHECK_CRC32, NULL,
			compressible, 0, out, &out_pos, sizeof(out)), LZMA_OK);
	assert_uint(out_pos, >, 2 * LZMA_STREAM_HEADER_SIZE);
	decompress_and_compare(out, out_pos, compressible, 0);

	// Empty filter chain must be rejected even with in_size == 0.
	lzma_filter empty_filters[] = {
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	out_pos = 3;
	assert_lzma_ret(lzma_stream_buffer_encode(
			empty_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 3);

	// More than LZMA_FILTERS_MAX filters must be rejected.
	lzma_filter too_many_filters[] = {
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			too_many_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 3);

	// Non-.xz filter (LZMA1) must be rejected.
	lzma_filter lzma1_filters[] = {
		{ LZMA_FILTER_LZMA1, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			lzma1_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)), LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 3);

	// Unknown filter ID must be rejected.
	lzma_filter unknown_filters[] = {
		{ 5555, NULL },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			unknown_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 3);

	// Invalid filter options (dict_size = 0) must be rejected.
	lzma_options_lzma bad_opt = opt_lzma2;
	bad_opt.dict_size = 0;
	lzma_filter bad_opt_filters[] = {
		{ LZMA_FILTER_LZMA2, &bad_opt },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			bad_opt_filters, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 3);

	// LZMA2 with NULL options must return LZMA_PROG_ERROR (matching
	// in_size > 0) without dereferencing NULL.
	lzma_filter lzma2_null_opt[] = {
		{ LZMA_FILTER_LZMA2, NULL },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			lzma2_null_opt, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_PROG_ERROR);
	assert_uint_eq(out_pos, 3);

	// Invalid chain order with LZMA2(NULL) followed by LZMA2 must be
	// rejected with LZMA_OPTIONS_ERROR by lzma_validate_chain().
	lzma_filter lzma2_twice[] = {
		{ LZMA_FILTER_LZMA2, NULL },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			lzma2_twice, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 3);

#	ifdef HAVE_ENCODER_DELTA
	// Invalid filter chain order (Delta alone without LZMA2) must be
	// rejected even when in_size == 0.
	lzma_options_delta opt_delta = { .dist = 1 };
	lzma_filter delta_only[] = {
		{ LZMA_FILTER_DELTA, &opt_delta },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			delta_only, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 3);

	// Delta with NULL options followed by LZMA2 must return
	// LZMA_OPTIONS_ERROR (matching in_size > 0).
	lzma_filter delta_null_opt[] = {
		{ LZMA_FILTER_DELTA, NULL },
		{ LZMA_FILTER_LZMA2, &opt_lzma2 },
		{ LZMA_VLI_UNKNOWN, NULL },
	};
	assert_lzma_ret(lzma_stream_buffer_encode(
			delta_null_opt, LZMA_CHECK_CRC32, NULL,
			NULL, 0, out, &out_pos, sizeof(out)),
			LZMA_OPTIONS_ERROR);
	assert_uint_eq(out_pos, 3);
#	endif
#endif
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);

	tuktest_run(test_stream_buffer_bound);
	tuktest_run(test_easy_encoder_memusage);
	tuktest_run(test_easy_buffer_encode);
	tuktest_run(test_stream_buffer_encode);
	tuktest_run(test_stream_buffer_encode_empty);

	return tuktest_end();
}
