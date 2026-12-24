// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       test_raw.c
/// \brief      Test raw encoding and decoding
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "tests.h"


// Before the commit
// "liblzma: Silence Valgrind and -fsanitize=memory with a preset dictionary":
// This can fail with -fsanitize=memory or with Valgrind due to the use of
// an uninitialized value. The uninitialized value was eventually ignored,
// so the sanitizer and Valgrind errors were the only real problem.
static void
test_preset_dict(void)
{
#if !defined(HAVE_ENCODERS) || !defined(HAVE_DECODERS)
	assert_skip("Encoder or decoder support disabled");
#else
	static const uint8_t preset_dict[] = { 1, 2, 3, 4, 1, 2, 3, 4 };

	static const uint8_t in[16] = { 1, 2, 3, 4,  1, 2, 3, 4,
					9, 0, 0, 0,  0, 0, 0, 0 };
	uint8_t encoded[128];
	uint8_t decoded[16];

	lzma_options_lzma opt_lzma2;
	assert_false(lzma_lzma_preset(&opt_lzma2, 4));

	opt_lzma2.dict_size = 4096;
	opt_lzma2.nice_len = 4;

	opt_lzma2.preset_dict = preset_dict;
	opt_lzma2.preset_dict_size = sizeof(preset_dict);

	lzma_filter filters[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt_lzma2 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	size_t enc_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			encoded, &enc_size, sizeof(encoded)), LZMA_OK);
	assert_uint(enc_size, >, 0);
	assert_uint(enc_size, <=, sizeof(encoded));

	size_t in_pos = 0;
	size_t dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			encoded, &in_pos, enc_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_OK);
	assert_uint_eq(in_pos, enc_size);
	assert_uint_eq(dec_size, sizeof(in));
	assert_array_eq(in, decoded, sizeof(in));

	// Decoding without a preset dictionary will fail because the raw
	// LZMA2 stream doesn't start with a dictionary reset.
	opt_lzma2.preset_dict = NULL;
	opt_lzma2.preset_dict_size = 0;
	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			encoded, &in_pos, enc_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_DATA_ERROR);
#endif
}


static void
test_preset_dict_tail(void)
{
#if !defined(HAVE_ENCODER_LZMA2) || !defined(HAVE_DECODER_LZMA2)
	assert_skip("LZMA2 encoder or decoder support disabled");
#else
	// Part 1: preset_dict_size larger than both dict_size and the
	// internal match finder buffer (mf->size). The encoder must only
	// process the last dict_size bytes (avoiding hashing the prefix
	// and avoiding unsigned underflow in move_window()).
	const uint32_t dict_size = 4096;
	const uint32_t big_size = 700000;
	uint8_t *big_pdict = tuktest_malloc(big_size);

	// Initialize the discarded prefix and populate the dict_size-byte
	// tail. Part 1 verifies byte-for-byte tail equivalence and
	// exercises preset_dict_size > mf->size for move_window()
	// unsigned-integer-overflow safety.
	memset(big_pdict, 0xA5, big_size - dict_size);
	for (uint32_t i = 0; i < dict_size; ++i)
		big_pdict[big_size - dict_size + i] = (uint8_t)(i * 31U + 7U);

	// Input matches data near the start and end of the dict_size tail.
	uint8_t in[64];
	memcpy(in, big_pdict + big_size - dict_size + 16, 32);
	memcpy(in + 32, big_pdict + big_size - 32, 32);

	uint8_t enc_tail[256];
	uint8_t enc_big[256];
	uint8_t decoded[sizeof(in)];

	lzma_options_lzma opt;
	assert_false(lzma_lzma_preset(&opt, 6));
	opt.dict_size = dict_size;

	lzma_filter filters[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	// Encode with only the dict_size-byte tail.
	opt.preset_dict = big_pdict + big_size - dict_size;
	opt.preset_dict_size = dict_size;
	size_t enc_tail_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			enc_tail, &enc_tail_size, sizeof(enc_tail)), LZMA_OK);

	// Encode with the full 700000-byte preset dictionary.
	opt.preset_dict = big_pdict;
	opt.preset_dict_size = big_size;
	size_t enc_big_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			enc_big, &enc_big_size, sizeof(enc_big)), LZMA_OK);

	// The encoded output must be byte-for-byte identical.
	assert_uint_eq(enc_big_size, enc_tail_size);
	assert_array_eq(enc_big, enc_tail, enc_tail_size);

	// Decode with the oversized preset dictionary and verify round-trip.
	size_t in_pos = 0;
	size_t dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			enc_big, &in_pos, enc_big_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_OK);
	assert_uint_eq(in_pos, enc_big_size);
	assert_uint_eq(dec_size, sizeof(in));
	assert_array_eq(in, decoded, sizeof(in));

#	if defined(HAVE_ENCODER_LZMA1) && defined(HAVE_DECODER_LZMA1)
	// Repeat the oversized preset dictionary check with LZMA1.
	filters[0].id = LZMA_FILTER_LZMA1;
	opt.preset_dict = big_pdict + big_size - dict_size;
	opt.preset_dict_size = dict_size;
	enc_tail_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			enc_tail, &enc_tail_size, sizeof(enc_tail)), LZMA_OK);

	opt.preset_dict = big_pdict;
	opt.preset_dict_size = big_size;
	enc_big_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL, in, sizeof(in),
			enc_big, &enc_big_size, sizeof(enc_big)), LZMA_OK);
	assert_uint_eq(enc_big_size, enc_tail_size);
	assert_array_eq(enc_big, enc_tail, enc_tail_size);

	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			enc_big, &in_pos, enc_big_size,
			decoded, &dec_size, sizeof(decoded)), LZMA_OK);
	assert_uint_eq(in_pos, enc_big_size);
	assert_uint_eq(dec_size, sizeof(in));
	assert_array_eq(in, decoded, sizeof(in));
	filters[0].id = LZMA_FILTER_LZMA2;
#	endif

	// Part 2: Non-16-byte-aligned dict_size with a larger preset_dict.
	// The decoder rounds dict_size up to a multiple of 16 for buffer
	// allocation, but must still clamp preset_dict to the caller's
	// unrounded dict_size so bytes before the dict_size-byte tail are
	// never exposed as valid match history.
	const uint32_t unaligned_dict = 5000;
	const uint32_t rounded_dict = 5008;
	uint8_t *pdict = tuktest_malloc(rounded_dict);
	memset(pdict, 0x55, rounded_dict);

	// Place 24 distinct bytes at pdict[0..23] so that the first 8 bytes
	// lie strictly before the last 5000 bytes of pdict, while the 24-byte
	// match compresses well enough that LZMA2 emits a compressed LZMA
	// chunk (not an uncompressed chunk) referencing distance 5007.
	uint8_t match_prefix[24];
	for (size_t i = 0; i < sizeof(match_prefix); ++i)
		match_prefix[i] = (uint8_t)(0x80U + i);
	memcpy(pdict, match_prefix, sizeof(match_prefix));

	assert_false(lzma_lzma_preset(&opt, 6));
	opt.dict_size = rounded_dict;
	opt.preset_dict = pdict;
	opt.preset_dict_size = rounded_dict;

	uint8_t enc_prefix[128];
	size_t enc_prefix_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL,
			match_prefix, sizeof(match_prefix),
			enc_prefix, &enc_prefix_size, sizeof(enc_prefix)),
			LZMA_OK);
	// Confirm LZMA2 compressed it (first control byte >= 0x80).
	assert_uint(enc_prefix[0], >=, 0x80);

	// Decoding with dict_size = 5008 succeeds because pdict[0..7] is
	// within the 5008-byte dictionary.
	uint8_t dec_small[sizeof(match_prefix)];
	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			enc_prefix, &in_pos, enc_prefix_size,
			dec_small, &dec_size, sizeof(dec_small)), LZMA_OK);
	assert_uint_eq(dec_size, sizeof(match_prefix));
	assert_array_eq(dec_small, match_prefix, sizeof(match_prefix));

	// Decoding the same stream with dict_size = 5000 must reject the
	// match referencing bytes before the last 5000 bytes of pdict.
	opt.dict_size = unaligned_dict;
	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			enc_prefix, &in_pos, enc_prefix_size,
			dec_small, &dec_size, sizeof(dec_small)),
			LZMA_DATA_ERROR);

	// Encoding and decoding with dict_size = 5000 and preset_dict_size =
	// 5008 succeeds cleanly because the encoder also clamps to 5000.
	enc_prefix_size = 0;
	assert_lzma_ret(lzma_raw_buffer_encode(filters, NULL,
			match_prefix, sizeof(match_prefix),
			enc_prefix, &enc_prefix_size, sizeof(enc_prefix)),
			LZMA_OK);
	in_pos = 0;
	dec_size = 0;
	assert_lzma_ret(lzma_raw_buffer_decode(filters, NULL,
			enc_prefix, &in_pos, enc_prefix_size,
			dec_small, &dec_size, sizeof(dec_small)), LZMA_OK);
	assert_uint_eq(dec_size, sizeof(match_prefix));
	assert_array_eq(dec_small, match_prefix, sizeof(match_prefix));
#endif
}


static void
test_filters_update_atomic(void)
{
#if !defined(HAVE_ENCODER_LZMA2) || !defined(HAVE_ENCODER_DELTA)
	assert_skip("LZMA2 or Delta encoder support disabled");
#else
	lzma_options_lzma opt1;
	assert_false(lzma_lzma_preset(&opt1, 0));
	opt1.dict_size = 4096;
	opt1.lc = 3;
	opt1.lp = 0;
	opt1.pb = 2;

	lzma_options_lzma opt2 = opt1;
	opt2.lc = 0;
	opt2.lp = 4;
	opt2.pb = 4;

	lzma_options_delta opt_delta = {
		.type = LZMA_DELTA_TYPE_BYTE,
		.dist = 1,
	};

	lzma_filter f_orig[] = {
		{ .id = LZMA_FILTER_LZMA2, .options = &opt1 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};
	lzma_filter f_mismatch[] = {
		{ .id = LZMA_FILTER_DELTA, .options = &opt_delta },
		{ .id = LZMA_FILTER_LZMA2, .options = &opt2 },
		{ .id = LZMA_VLI_UNKNOWN, .options = NULL },
	};

	static const uint8_t p1[] = "Hello world part 1! AAAAAAAAAAAAAAAA";
	static const uint8_t p2[] = "Hello world part 2! BBBBBBBBBBBBBBBB";
	uint8_t out_ref[512];
	uint8_t out_test[512];

	// 1. Raw encoder: failed lzma_filters_update() must leave LZMA2
	// options unchanged so output is identical to the reference stream.
	lzma_stream strm = LZMA_STREAM_INIT;
	assert_lzma_ret(lzma_raw_encoder(&strm, f_orig), LZMA_OK);
	strm.next_in = p1;
	strm.avail_in = sizeof(p1);
	strm.next_out = out_ref;
	strm.avail_out = sizeof(out_ref);
	assert_lzma_ret(lzma_code(&strm, LZMA_SYNC_FLUSH), LZMA_STREAM_END);
	strm.next_in = p2;
	strm.avail_in = sizeof(p2);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t ref_raw_size = (size_t)strm.total_out;
	lzma_end(&strm);

	assert_lzma_ret(lzma_raw_encoder(&strm, f_orig), LZMA_OK);
	strm.next_in = p1;
	strm.avail_in = sizeof(p1);
	strm.next_out = out_test;
	strm.avail_out = sizeof(out_test);
	assert_lzma_ret(lzma_code(&strm, LZMA_SYNC_FLUSH), LZMA_STREAM_END);

	// Attempting to change the filter chain mid-stream must fail with
	// LZMA_PROG_ERROR and must NOT mutate LZMA2 lc/lp/pb.
	assert_lzma_ret(lzma_filters_update(&strm, f_mismatch),
			LZMA_PROG_ERROR);

	strm.next_in = p2;
	strm.avail_in = sizeof(p2);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t test_raw_size = (size_t)strm.total_out;
	lzma_end(&strm);

	assert_uint_eq(test_raw_size, ref_raw_size);
	assert_array_eq(out_test, out_ref, ref_raw_size);

	// 2. Stream encoder: verify the same atomicity mid-block after
	// LZMA_SYNC_FLUSH.
	assert_lzma_ret(lzma_stream_encoder(&strm, f_orig, LZMA_CHECK_CRC32),
			LZMA_OK);
	strm.next_in = p1;
	strm.avail_in = sizeof(p1);
	strm.next_out = out_ref;
	strm.avail_out = sizeof(out_ref);
	assert_lzma_ret(lzma_code(&strm, LZMA_SYNC_FLUSH), LZMA_STREAM_END);
	strm.next_in = p2;
	strm.avail_in = sizeof(p2);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t ref_strm_size = (size_t)strm.total_out;
	lzma_end(&strm);

	assert_lzma_ret(lzma_stream_encoder(&strm, f_orig, LZMA_CHECK_CRC32),
			LZMA_OK);
	strm.next_in = p1;
	strm.avail_in = sizeof(p1);
	strm.next_out = out_test;
	strm.avail_out = sizeof(out_test);
	assert_lzma_ret(lzma_code(&strm, LZMA_SYNC_FLUSH), LZMA_STREAM_END);

	assert_lzma_ret(lzma_filters_update(&strm, f_mismatch),
			LZMA_PROG_ERROR);

	strm.next_in = p2;
	strm.avail_in = sizeof(p2);
	assert_lzma_ret(lzma_code(&strm, LZMA_FINISH), LZMA_STREAM_END);
	const size_t test_strm_size = (size_t)strm.total_out;
	lzma_end(&strm);

	assert_uint_eq(test_strm_size, ref_strm_size);
	assert_array_eq(out_test, out_ref, ref_strm_size);
#endif
}


extern int
main(int argc, char **argv)
{
	tuktest_start(argc, argv);
	tuktest_run(test_preset_dict);
	tuktest_run(test_preset_dict_tail);
	tuktest_run(test_filters_update_atomic);
	return tuktest_end();
}
