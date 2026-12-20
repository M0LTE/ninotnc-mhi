/* Generated from M0LTE.OfdmFm StandardFormats for the bounded Z=16 subset,
 * formats 192..198. Each entry keeps the reference InfoBits value and the
 * longest payload symbol count whose info bits fit the Z=16 LDPC block. */
#define M0_OFDM_FORMAT_COUNT 7u
#define M0_OFDM_FORMAT_FIRST 192u
#define M0_OFDM_FORMAT_LAST 198u
#define M0_OFDM_PAYLOAD_ENTRIES 40u
static const uint8_t m0_format_symbol_max[M0_OFDM_FORMAT_COUNT] = {32u, 28u, 24u, 24u, 20u, 16u, 16u};
static const uint8_t m0_format_bits[M0_OFDM_FORMAT_COUNT] = {1u, 1u, 1u, 1u, 1u, 1u, 2u};
static const uint16_t m0_format_info_off[M0_OFDM_FORMAT_COUNT] = {0u, 8u, 15u, 21u, 27u, 32u, 36u};
static const uint16_t m0_format_rate_bps_table[M0_OFDM_FORMAT_COUNT] = {255u, 288u, 326u, 369u, 418u, 473u, 535u};
static const uint16_t m0_format_info_table[M0_OFDM_PAYLOAD_ENTRIES] = {
    40u, 88u, 128u, 176u, 224u, 264u, 312u, 352u, 48u, 96u,
    152u, 200u, 248u, 304u, 352u, 56u, 112u, 168u, 224u, 280u,
    344u, 64u, 128u, 192u, 256u, 320u, 384u, 72u, 144u, 216u,
    288u, 360u, 80u, 160u, 248u, 328u, 88u, 184u, 280u, 376u,
};
