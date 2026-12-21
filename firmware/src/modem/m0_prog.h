/*
 * Program-memory tables for the 512GP OFDM build. The 512GP work union is
 * mapped into the upper data window with DSRPAG = DSWPAG = 1, so the OFDM
 * read-only tables are marked program-space and read with table-read
 * helpers instead of the PSV upper window. Host builds and the 256GP image
 * use ordinary const tables and direct indexing.
 */
#ifndef HELLO_M0_PROG_H
#define HELLO_M0_PROG_H

#include <stdint.h>

#if defined(__XC16__) && defined(APP_CHIP_512) && APP_CHIP_512
#include <xc.h>
#define M0_OFDM_PROG_CONST __attribute__((space(prog)))

static inline __attribute__((always_inline)) uint8_t
m0_prog_tbl_u8(uint32_t addr)
{
    TBLPAG = (uint16_t)((addr >> 16) & 0xFFu);
    return __builtin_tblrdlb((uint16_t)addr);
}

static inline __attribute__((always_inline)) uint16_t
m0_prog_tbl_u16(uint32_t addr)
{
    TBLPAG = (uint16_t)((addr >> 16) & 0xFFu);
    return __builtin_tblrdl((uint16_t)addr);
}

static inline __attribute__((always_inline)) uint32_t
m0_prog_tbl_u32(uint32_t addr)
{
    uint16_t lo = m0_prog_tbl_u16(addr);
    uint16_t hi = m0_prog_tbl_u16(addr + 2ul);
    return ((uint32_t)hi << 16) | (uint32_t)lo;
}

#define M0_PROG_BASE(arr) \
    ((((uint32_t)__builtin_tblpage(&(arr)) & 0xFFul) << 16) | \
     (uint32_t)__builtin_tbloffset(&(arr)))
#define M0_PRD_U8(arr, i) \
    m0_prog_tbl_u8(M0_PROG_BASE(arr) + (uint32_t)(i))
#define M0_PRD_U16(arr, i) \
    m0_prog_tbl_u16(M0_PROG_BASE(arr) + ((uint32_t)(i) * 2ul))
#define M0_PRD_I16(arr, i) ((int16_t)M0_PRD_U16(arr, i))
#define M0_PRD_I32(arr, i) \
    ((int32_t)m0_prog_tbl_u32(M0_PROG_BASE(arr) + ((uint32_t)(i) * 4ul)))
#define M0_PRD_U8_2(arr, i, j, ncols) \
    m0_prog_tbl_u8(M0_PROG_BASE((arr)[0]) + \
                   ((uint32_t)(i) * (uint32_t)(ncols) + (uint32_t)(j)))
#else
#define M0_OFDM_PROG_CONST
#define M0_PRD_U8(arr, i) ((uint8_t)((arr)[i]))
#define M0_PRD_U16(arr, i) ((uint16_t)((arr)[i]))
#define M0_PRD_I16(arr, i) ((int16_t)((arr)[i]))
#define M0_PRD_I32(arr, i) ((int32_t)((arr)[i]))
#define M0_PRD_U8_2(arr, i, j, ncols) ((uint8_t)((arr)[i][j]))
#endif

#endif /* HELLO_M0_PROG_H */
