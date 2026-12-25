
D:\EGA\STM32\stm32_mda_test_new\.pio\build\ega_unified\firmware.elf:     file format elf32-littlearm


Disassembly of section .text:

08006b18 <TIM4_IRQHandler>:
 8006b18:	4a66      	ldr	r2, [pc, #408]	@ (8006cb4 <TIM4_IRQHandler+0x19c>)
 8006b1a:	6913      	ldr	r3, [r2, #16]
 8006b1c:	f023 0302 	bic.w	r3, r3, #2
 8006b20:	b530      	push	{r4, r5, lr}
 8006b22:	6113      	str	r3, [r2, #16]
 8006b24:	4b64      	ldr	r3, [pc, #400]	@ (8006cb8 <TIM4_IRQHandler+0x1a0>)
 8006b26:	881a      	ldrh	r2, [r3, #0]
 8006b28:	f5b2 7faf 	cmp.w	r2, #350	@ 0x15e
 8006b2c:	4a63      	ldr	r2, [pc, #396]	@ (8006cbc <TIM4_IRQHandler+0x1a4>)
 8006b2e:	f0c0 80bf 	bcc.w	8006cb0 <TIM4_IRQHandler+0x198>
 8006b32:	8819      	ldrh	r1, [r3, #0]
 8006b34:	f5b1 7fb5 	cmp.w	r1, #362	@ 0x16a
 8006b38:	f200 80ba 	bhi.w	8006cb0 <TIM4_IRQHandler+0x198>
 8006b3c:	f44f 0100 	mov.w	r1, #8388608	@ 0x800000
 8006b40:	6191      	str	r1, [r2, #24]
 8006b42:	8819      	ldrh	r1, [r3, #0]
 8006b44:	f5b1 7faf 	cmp.w	r1, #350	@ 0x15e
 8006b48:	f080 809c 	bcs.w	8006c84 <TIM4_IRQHandler+0x16c>
 8006b4c:	6859      	ldr	r1, [r3, #4]
 8006b4e:	881c      	ldrh	r4, [r3, #0]
 8006b50:	2528      	movs	r5, #40	@ 0x28
 8006b52:	2000      	movs	r0, #0
 8006b54:	fb05 1404 	mla	r4, r5, r4, r1
 8006b58:	5c21      	ldrb	r1, [r4, r0]
 8006b5a:	b2c9      	uxtb	r1, r1
 8006b5c:	f011 0f80 	tst.w	r1, #128	@ 0x80
 8006b60:	bf14      	ite	ne
 8006b62:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006b66:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006b6a:	6195      	str	r5, [r2, #24]
 8006b6c:	bf00      	nop
 8006b6e:	bf00      	nop
 8006b70:	bf00      	nop
 8006b72:	bf00      	nop
 8006b74:	bf00      	nop
 8006b76:	bf00      	nop
 8006b78:	bf00      	nop
 8006b7a:	bf00      	nop
 8006b7c:	bf00      	nop
 8006b7e:	bf00      	nop
 8006b80:	f011 0f40 	tst.w	r1, #64	@ 0x40
 8006b84:	bf14      	ite	ne
 8006b86:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006b8a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006b8e:	6195      	str	r5, [r2, #24]
 8006b90:	bf00      	nop
 8006b92:	bf00      	nop
 8006b94:	bf00      	nop
 8006b96:	bf00      	nop
 8006b98:	bf00      	nop
 8006b9a:	bf00      	nop
 8006b9c:	bf00      	nop
 8006b9e:	bf00      	nop
 8006ba0:	bf00      	nop
 8006ba2:	bf00      	nop
 8006ba4:	f011 0f20 	tst.w	r1, #32
 8006ba8:	bf14      	ite	ne
 8006baa:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006bae:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006bb2:	6195      	str	r5, [r2, #24]
 8006bb4:	bf00      	nop
 8006bb6:	bf00      	nop
 8006bb8:	bf00      	nop
 8006bba:	bf00      	nop
 8006bbc:	bf00      	nop
 8006bbe:	bf00      	nop
 8006bc0:	bf00      	nop
 8006bc2:	bf00      	nop
 8006bc4:	bf00      	nop
 8006bc6:	bf00      	nop
 8006bc8:	f011 0f10 	tst.w	r1, #16
 8006bcc:	bf14      	ite	ne
 8006bce:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006bd2:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006bd6:	6195      	str	r5, [r2, #24]
 8006bd8:	bf00      	nop
 8006bda:	bf00      	nop
 8006bdc:	bf00      	nop
 8006bde:	bf00      	nop
 8006be0:	bf00      	nop
 8006be2:	bf00      	nop
 8006be4:	bf00      	nop
 8006be6:	bf00      	nop
 8006be8:	bf00      	nop
 8006bea:	bf00      	nop
 8006bec:	f011 0f08 	tst.w	r1, #8
 8006bf0:	bf14      	ite	ne
 8006bf2:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006bf6:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006bfa:	6195      	str	r5, [r2, #24]
 8006bfc:	bf00      	nop
 8006bfe:	bf00      	nop
 8006c00:	bf00      	nop
 8006c02:	bf00      	nop
 8006c04:	bf00      	nop
 8006c06:	bf00      	nop
 8006c08:	bf00      	nop
 8006c0a:	bf00      	nop
 8006c0c:	bf00      	nop
 8006c0e:	bf00      	nop
 8006c10:	f011 0f04 	tst.w	r1, #4
 8006c14:	bf14      	ite	ne
 8006c16:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c1a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c1e:	6195      	str	r5, [r2, #24]
 8006c20:	bf00      	nop
 8006c22:	bf00      	nop
 8006c24:	bf00      	nop
 8006c26:	bf00      	nop
 8006c28:	bf00      	nop
 8006c2a:	bf00      	nop
 8006c2c:	bf00      	nop
 8006c2e:	bf00      	nop
 8006c30:	bf00      	nop
 8006c32:	bf00      	nop
 8006c34:	f011 0f02 	tst.w	r1, #2
 8006c38:	bf14      	ite	ne
 8006c3a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006c3e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006c42:	6195      	str	r5, [r2, #24]
 8006c44:	bf00      	nop
 8006c46:	bf00      	nop
 8006c48:	bf00      	nop
 8006c4a:	bf00      	nop
 8006c4c:	bf00      	nop
 8006c4e:	bf00      	nop
 8006c50:	bf00      	nop
 8006c52:	bf00      	nop
 8006c54:	bf00      	nop
 8006c56:	bf00      	nop
 8006c58:	f011 0f01 	tst.w	r1, #1
 8006c5c:	bf14      	ite	ne
 8006c5e:	f44f 7180 	movne.w	r1, #256	@ 0x100
 8006c62:	f04f 7180 	moveq.w	r1, #16777216	@ 0x1000000
 8006c66:	6191      	str	r1, [r2, #24]
 8006c68:	bf00      	nop
 8006c6a:	bf00      	nop
 8006c6c:	bf00      	nop
 8006c6e:	bf00      	nop
 8006c70:	bf00      	nop
 8006c72:	bf00      	nop
 8006c74:	bf00      	nop
 8006c76:	bf00      	nop
 8006c78:	bf00      	nop
 8006c7a:	bf00      	nop
 8006c7c:	3001      	adds	r0, #1
 8006c7e:	2828      	cmp	r0, #40	@ 0x28
 8006c80:	f47f af6a 	bne.w	8006b58 <TIM4_IRQHandler+0x40>
 8006c84:	f04f 7180 	mov.w	r1, #16777216	@ 0x1000000
 8006c88:	6191      	str	r1, [r2, #24]
 8006c8a:	881a      	ldrh	r2, [r3, #0]
 8006c8c:	3201      	adds	r2, #1
 8006c8e:	b292      	uxth	r2, r2
 8006c90:	801a      	strh	r2, [r3, #0]
 8006c92:	881a      	ldrh	r2, [r3, #0]
 8006c94:	f5b2 7fba 	cmp.w	r2, #372	@ 0x174
 8006c98:	d309      	bcc.n	8006cae <TIM4_IRQHandler+0x196>
 8006c9a:	2100      	movs	r1, #0
 8006c9c:	8019      	strh	r1, [r3, #0]
 8006c9e:	68da      	ldr	r2, [r3, #12]
 8006ca0:	3201      	adds	r2, #1
 8006ca2:	60da      	str	r2, [r3, #12]
 8006ca4:	689a      	ldr	r2, [r3, #8]
 8006ca6:	b112      	cbz	r2, 8006cae <TIM4_IRQHandler+0x196>
 8006ca8:	689a      	ldr	r2, [r3, #8]
 8006caa:	605a      	str	r2, [r3, #4]
 8006cac:	6099      	str	r1, [r3, #8]
 8006cae:	bd30      	pop	{r4, r5, pc}
 8006cb0:	2180      	movs	r1, #128	@ 0x80
 8006cb2:	e745      	b.n	8006b40 <TIM4_IRQHandler+0x28>
 8006cb4:	40000800 	.word	0x40000800
 8006cb8:	100001e4 	.word	0x100001e4
 8006cbc:	40020400 	.word	0x40020400
