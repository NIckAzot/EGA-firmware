
D:\EGA\STM32\stm32_mda_test_new\.pio\build\ega_unified\firmware.elf:     file format elf32-littlearm


Disassembly of section .text:

08006b78 <TIM4_IRQHandler>:
 8006b78:	4a66      	ldr	r2, [pc, #408]	@ (8006d14 <TIM4_IRQHandler+0x19c>)
 8006b7a:	6913      	ldr	r3, [r2, #16]
 8006b7c:	f023 0302 	bic.w	r3, r3, #2
 8006b80:	b530      	push	{r4, r5, lr}
 8006b82:	6113      	str	r3, [r2, #16]
 8006b84:	4b64      	ldr	r3, [pc, #400]	@ (8006d18 <TIM4_IRQHandler+0x1a0>)
 8006b86:	881a      	ldrh	r2, [r3, #0]
 8006b88:	f5b2 7faf 	cmp.w	r2, #350	@ 0x15e
 8006b8c:	4a63      	ldr	r2, [pc, #396]	@ (8006d1c <TIM4_IRQHandler+0x1a4>)
 8006b8e:	f0c0 80bf 	bcc.w	8006d10 <TIM4_IRQHandler+0x198>
 8006b92:	8819      	ldrh	r1, [r3, #0]
 8006b94:	f5b1 7fb5 	cmp.w	r1, #362	@ 0x16a
 8006b98:	f200 80ba 	bhi.w	8006d10 <TIM4_IRQHandler+0x198>
 8006b9c:	f44f 0100 	mov.w	r1, #8388608	@ 0x800000
 8006ba0:	6191      	str	r1, [r2, #24]
 8006ba2:	8819      	ldrh	r1, [r3, #0]
 8006ba4:	f5b1 7faf 	cmp.w	r1, #350	@ 0x15e
 8006ba8:	f080 809c 	bcs.w	8006ce4 <TIM4_IRQHandler+0x16c>
 8006bac:	6859      	ldr	r1, [r3, #4]
 8006bae:	881c      	ldrh	r4, [r3, #0]
 8006bb0:	2528      	movs	r5, #40	@ 0x28
 8006bb2:	2000      	movs	r0, #0
 8006bb4:	fb05 1404 	mla	r4, r5, r4, r1
 8006bb8:	5c21      	ldrb	r1, [r4, r0]
 8006bba:	b2c9      	uxtb	r1, r1
 8006bbc:	f011 0f80 	tst.w	r1, #128	@ 0x80
 8006bc0:	bf14      	ite	ne
 8006bc2:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006bc6:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006bca:	6195      	str	r5, [r2, #24]
 8006bcc:	bf00      	nop
 8006bce:	bf00      	nop
 8006bd0:	bf00      	nop
 8006bd2:	bf00      	nop
 8006bd4:	bf00      	nop
 8006bd6:	bf00      	nop
 8006bd8:	bf00      	nop
 8006bda:	bf00      	nop
 8006bdc:	bf00      	nop
 8006bde:	bf00      	nop
 8006be0:	f011 0f40 	tst.w	r1, #64	@ 0x40
 8006be4:	bf14      	ite	ne
 8006be6:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006bea:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006bee:	6195      	str	r5, [r2, #24]
 8006bf0:	bf00      	nop
 8006bf2:	bf00      	nop
 8006bf4:	bf00      	nop
 8006bf6:	bf00      	nop
 8006bf8:	bf00      	nop
 8006bfa:	bf00      	nop
 8006bfc:	bf00      	nop
 8006bfe:	bf00      	nop
 8006c00:	bf00      	nop
 8006c02:	bf00      	nop
 8006c04:	f011 0f20 	tst.w	r1, #32
 8006c08:	bf14      	ite	ne
 8006c0a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c0e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c12:	6195      	str	r5, [r2, #24]
 8006c14:	bf00      	nop
 8006c16:	bf00      	nop
 8006c18:	bf00      	nop
 8006c1a:	bf00      	nop
 8006c1c:	bf00      	nop
 8006c1e:	bf00      	nop
 8006c20:	bf00      	nop
 8006c22:	bf00      	nop
 8006c24:	bf00      	nop
 8006c26:	bf00      	nop
 8006c28:	f011 0f10 	tst.w	r1, #16
 8006c2c:	bf14      	ite	ne
 8006c2e:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c32:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c36:	6195      	str	r5, [r2, #24]
 8006c38:	bf00      	nop
 8006c3a:	bf00      	nop
 8006c3c:	bf00      	nop
 8006c3e:	bf00      	nop
 8006c40:	bf00      	nop
 8006c42:	bf00      	nop
 8006c44:	bf00      	nop
 8006c46:	bf00      	nop
 8006c48:	bf00      	nop
 8006c4a:	bf00      	nop
 8006c4c:	f011 0f08 	tst.w	r1, #8
 8006c50:	bf14      	ite	ne
 8006c52:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c56:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c5a:	6195      	str	r5, [r2, #24]
 8006c5c:	bf00      	nop
 8006c5e:	bf00      	nop
 8006c60:	bf00      	nop
 8006c62:	bf00      	nop
 8006c64:	bf00      	nop
 8006c66:	bf00      	nop
 8006c68:	bf00      	nop
 8006c6a:	bf00      	nop
 8006c6c:	bf00      	nop
 8006c6e:	bf00      	nop
 8006c70:	f011 0f04 	tst.w	r1, #4
 8006c74:	bf14      	ite	ne
 8006c76:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c7a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c7e:	6195      	str	r5, [r2, #24]
 8006c80:	bf00      	nop
 8006c82:	bf00      	nop
 8006c84:	bf00      	nop
 8006c86:	bf00      	nop
 8006c88:	bf00      	nop
 8006c8a:	bf00      	nop
 8006c8c:	bf00      	nop
 8006c8e:	bf00      	nop
 8006c90:	bf00      	nop
 8006c92:	bf00      	nop
 8006c94:	f011 0f02 	tst.w	r1, #2
 8006c98:	bf14      	ite	ne
 8006c9a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c9e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006ca2:	6195      	str	r5, [r2, #24]
 8006ca4:	bf00      	nop
 8006ca6:	bf00      	nop
 8006ca8:	bf00      	nop
 8006caa:	bf00      	nop
 8006cac:	bf00      	nop
 8006cae:	bf00      	nop
 8006cb0:	bf00      	nop
 8006cb2:	bf00      	nop
 8006cb4:	bf00      	nop
 8006cb6:	bf00      	nop
 8006cb8:	f011 0f01 	tst.w	r1, #1
 8006cbc:	bf14      	ite	ne
 8006cbe:	f44f 7180 	movne.w	r1, #256	@ 0x100
 8006cc2:	f04f 7180 	moveq.w	r1, #16777216	@ 0x1000000
 8006cc6:	6191      	str	r1, [r2, #24]
 8006cc8:	bf00      	nop
 8006cca:	bf00      	nop
 8006ccc:	bf00      	nop
 8006cce:	bf00      	nop
 8006cd0:	bf00      	nop
 8006cd2:	bf00      	nop
 8006cd4:	bf00      	nop
 8006cd6:	bf00      	nop
 8006cd8:	bf00      	nop
 8006cda:	bf00      	nop
 8006cdc:	3001      	adds	r0, #1
 8006cde:	2828      	cmp	r0, #40	@ 0x28
 8006ce0:	f47f af6a 	bne.w	8006bb8 <TIM4_IRQHandler+0x40>
 8006ce4:	f04f 7180 	mov.w	r1, #16777216	@ 0x1000000
 8006ce8:	6191      	str	r1, [r2, #24]
 8006cea:	881a      	ldrh	r2, [r3, #0]
 8006cec:	3201      	adds	r2, #1
 8006cee:	b292      	uxth	r2, r2
 8006cf0:	801a      	strh	r2, [r3, #0]
 8006cf2:	881a      	ldrh	r2, [r3, #0]
 8006cf4:	f5b2 7fba 	cmp.w	r2, #372	@ 0x174
 8006cf8:	d309      	bcc.n	8006d0e <TIM4_IRQHandler+0x196>
 8006cfa:	2100      	movs	r1, #0
 8006cfc:	8019      	strh	r1, [r3, #0]
 8006cfe:	68da      	ldr	r2, [r3, #12]
 8006d00:	3201      	adds	r2, #1
 8006d02:	60da      	str	r2, [r3, #12]
 8006d04:	689a      	ldr	r2, [r3, #8]
 8006d06:	b112      	cbz	r2, 8006d0e <TIM4_IRQHandler+0x196>
 8006d08:	689a      	ldr	r2, [r3, #8]
 8006d0a:	605a      	str	r2, [r3, #4]
 8006d0c:	6099      	str	r1, [r3, #8]
 8006d0e:	bd30      	pop	{r4, r5, pc}
 8006d10:	2180      	movs	r1, #128	@ 0x80
 8006d12:	e745      	b.n	8006ba0 <TIM4_IRQHandler+0x28>
 8006d14:	40000800 	.word	0x40000800
 8006d18:	100001e4 	.word	0x100001e4
 8006d1c:	40020400 	.word	0x40020400
