/* Generated from M0LTE.OfdmFm StandardFormats for the single-block
 * Z=16/Z=32/Z=48/Z=64 subset, formats 192..198. Each entry keeps the
 * reference InfoBits value; symbol caps are the longest multiple of four up
 * to 1536 information bits (one LDPC block with larger lifting). */
#define M0_OFDM_FORMAT_COUNT 7u
#define M0_OFDM_FORMAT_FIRST 192u
#define M0_OFDM_FORMAT_LAST 198u
#define M0_OFDM_PAYLOAD_ENTRIES 166u
static const M0_OFDM_PROG_CONST uint8_t m0_format_symbol_max[7] = {
    136u, 120u, 104u, 88u, 80u, 72u, 64u,
};
static const M0_OFDM_PROG_CONST uint8_t m0_format_bits[M0_OFDM_FORMAT_COUNT] = {1u, 1u, 1u, 1u, 1u, 1u, 2u};
static const M0_OFDM_PROG_CONST uint16_t m0_format_info_off[7] = {
    0u, 34u, 64u, 90u, 112u, 132u, 150u,
};
static const M0_OFDM_PROG_CONST uint16_t m0_format_rate_bps_table[M0_OFDM_FORMAT_COUNT] = {255u, 288u, 326u, 369u, 418u, 473u, 535u};
static const M0_OFDM_PROG_CONST uint16_t m0_format_info_table[166] = {
    40u, 88u, 128u, 176u, 224u, 264u, 312u, 352u, 400u, 448u, 488u, 536u, 576u, 624u, 672u, 712u,
    760u, 800u, 848u, 896u, 936u, 984u, 1024u, 1072u, 1120u, 1160u, 1208u, 1248u, 1296u, 1344u, 1384u, 1432u,
    1472u, 1520u, 48u, 96u, 152u, 200u, 248u, 304u, 352u, 400u, 456u, 504u, 552u, 608u, 656u, 704u,
    760u, 808u, 856u, 912u, 960u, 1008u, 1064u, 1112u, 1160u, 1216u, 1264u, 1312u, 1368u, 1416u, 1464u, 1520u,
    56u, 112u, 168u, 224u, 280u, 344u, 400u, 456u, 512u, 568u, 624u, 688u, 744u, 800u, 856u, 912u,
    968u, 1032u, 1088u, 1144u, 1200u, 1256u, 1320u, 1376u, 1432u, 1488u, 64u, 128u, 192u, 256u, 320u, 384u,
    448u, 512u, 584u, 648u, 712u, 776u, 840u, 904u, 968u, 1032u, 1104u, 1168u, 1232u, 1296u, 1360u, 1424u,
    72u, 144u, 216u, 288u, 360u, 440u, 512u, 584u, 656u, 728u, 808u, 880u, 952u, 1024u, 1096u, 1176u,
    1248u, 1320u, 1392u, 1464u, 80u, 160u, 248u, 328u, 416u, 496u, 576u, 664u, 744u, 832u, 912u, 992u,
    1080u, 1160u, 1248u, 1328u, 1408u, 1496u, 88u, 184u, 280u, 376u, 464u, 560u, 656u, 752u, 840u, 936u,
    1032u, 1128u, 1224u, 1312u, 1408u, 1504u,
};
