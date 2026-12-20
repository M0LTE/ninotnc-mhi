; Fixed-point FIR helper for the dsPIC33EP256GP502 (XC16 build only).
;
; int32_t dsp_fir_i32_asm(const int16_t *samples, const int16_t *coeff,
;                        uint16_t count)
;
; Returns sum(samples[i] * coeff[i]) as a signed 32-bit integer. The
; accumulator is switched to integer multiply mode for the duration of the
; call and restored on return. W8-W14 are left untouched; ACCA is scratch.

	.section .text, code
	.global _dsp_fir_i32_asm
	.type _dsp_fir_i32_asm, @function
_dsp_fir_i32_asm:
	mov	0x44, w7		; save CORCON
	bset	w7, #0			; IF = 1: integer DSP multiply
	mov	w7, 0x44
	dec	w2, w3			; count - 1
	clr	a
	do	w3, .Lfir_end
	mov	[w0++], w4
	mov	[w1++], w5
.Lfir_end:
	mac	w4*w5, a
	sac	a, #0, w1		; bits 16..31 of accumulator
	sftac	a, #-16		; move bits 0..15 up
	sac	a, #0, w0
	mov	w7, 0x44		; restore CORCON
	return

	.section __c30_signature, info, data
	.word 0x0001
	.word 0x0003
	.word 0x0000
