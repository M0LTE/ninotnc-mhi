/* Generated from M0LTE.OfdmFm StandardFormats for the single-block Z=16/Z=32
 * subset, formats 192..198. Each entry keeps the reference InfoBits value;
 * symbol caps are the longest multiple of four up to 768 information bits. */
#define M0_OFDM_FORMAT_COUNT 7u
#define M0_OFDM_FORMAT_FIRST 192u
#define M0_OFDM_FORMAT_LAST 198u
#define M0_OFDM_PAYLOAD_ENTRIES 83u
static const uint8_t m0_format_symbol_max[7] = {
    68u,60u,52u,44u,40u,36u,32u,
};
static const uint8_t m0_format_bits[M0_OFDM_FORMAT_COUNT] = {1u, 1u, 1u, 1u, 1u, 1u, 2u};
static const uint16_t m0_format_info_off[7] = {
    0u,17u,32u,45u,56u,66u,75u,
};
static const uint16_t m0_format_rate_bps_table[M0_OFDM_FORMAT_COUNT] = {255u, 288u, 326u, 369u, 418u, 473u, 535u};
static const uint16_t m0_format_info_table[83] = {
    40u,88u,128u,176u,224u,264u,312u,352u,400u,448u,488u,536u,576u,624u,672u,712u,
    760u,48u,96u,152u,200u,248u,304u,352u,400u,456u,504u,552u,608u,656u,704u,760u,
    56u,112u,168u,224u,280u,344u,400u,456u,512u,568u,624u,688u,744u,64u,128u,192u,
    256u,320u,384u,448u,512u,584u,648u,712u,72u,144u,216u,288u,360u,440u,512u,584u,
    656u,728u,80u,160u,248u,328u,416u,496u,576u,664u,744u,88u,184u,280u,376u,464u,
    560u,656u,752u,
};
