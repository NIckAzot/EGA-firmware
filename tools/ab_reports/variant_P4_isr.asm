
D:\EGA\STM32\stm32_mda_test_new\.pio\build\ega_unified\firmware.elf:     file format elf32-littlearm


Disassembly of section .text:

08006ce0 <TIM4_IRQHandler>:
 8006ce0:	4a66      	ldr	r2, [pc, #408]	@ (8006e7c <TIM4_IRQHandler+0x19c>)
 8006ce2:	6913      	ldr	r3, [r2, #16]
 8006ce4:	f023 0302 	bic.w	r3, r3, #2
 8006ce8:	b530      	push	{r4, r5, lr}
 8006cea:	6113      	str	r3, [r2, #16]
 8006cec:	4b64      	ldr	r3, [pc, #400]	@ (8006e80 <TIM4_IRQHandler+0x1a0>)
 8006cee:	881a      	ldrh	r2, [r3, #0]
 8006cf0:	f5b2 7faf 	cmp.w	r2, #350	@ 0x15e
 8006cf4:	4a63      	ldr	r2, [pc, #396]	@ (8006e84 <TIM4_IRQHandler+0x1a4>)
 8006cf6:	f0c0 80bf 	bcc.w	8006e78 <TIM4_IRQHandler+0x198>
 8006cfa:	8819      	ldrh	r1, [r3, #0]
 8006cfc:	f5b1 7fb5 	cmp.w	r1, #362	@ 0x16a
 8006d00:	f200 80ba 	bhi.w	8006e78 <TIM4_IRQHandler+0x198>
 8006d04:	f44f 0100 	mov.w	r1, #8388608	@ 0x800000
 8006d08:	6191      	str	r1, [r2, #24]
 8006d0a:	8819      	ldrh	r1, [r3, #0]
 8006d0c:	f5b1 7faf 	cmp.w	r1, #350	@ 0x15e
 8006d10:	f080 809c 	bcs.w	8006e4c <TIM4_IRQHandler+0x16c>
 8006d14:	6859      	ldr	r1, [r3, #4]
 8006d16:	881c      	ldrh	r4, [r3, #0]
 8006d18:	2528      	movs	r5, #40	@ 0x28
 8006d1a:	2000      	movs	r0, #0
 8006d1c:	fb05 1404 	mla	r4, r5, r4, r1
 8006d20:	5c21      	ldrb	r1, [r4, r0]
 8006d22:	b2c9      	uxtb	r1, r1
 8006d24:	f011 0f80 	tst.w	r1, #128	@ 0x80
 8006d28:	bf14      	ite	ne
 8006d2a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d2e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d32:	6195      	str	r5, [r2, #24]
 8006d34:	bf00      	nop
 8006d36:	bf00      	nop
 8006d38:	bf00      	nop
 8006d3a:	bf00      	nop
 8006d3c:	bf00      	nop
 8006d3e:	bf00      	nop
 8006d40:	bf00      	nop
 8006d42:	bf00      	nop
 8006d44:	bf00      	nop
 8006d46:	bf00      	nop
 8006d48:	f011 0f40 	tst.w	r1, #64	@ 0x40
 8006d4c:	bf14      	ite	ne
 8006d4e:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d52:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d56:	6195      	str	r5, [r2, #24]
 8006d58:	bf00      	nop
 8006d5a:	bf00      	nop
 8006d5c:	bf00      	nop
 8006d5e:	bf00      	nop
 8006d60:	bf00      	nop
 8006d62:	bf00      	nop
 8006d64:	bf00      	nop
 8006d66:	bf00      	nop
 8006d68:	bf00      	nop
 8006d6a:	bf00      	nop
 8006d6c:	f011 0f20 	tst.w	r1, #32
 8006d70:	bf14      	ite	ne
 8006d72:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d76:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d7a:	6195      	str	r5, [r2, #24]
 8006d7c:	bf00      	nop
 8006d7e:	bf00      	nop
 8006d80:	bf00      	nop
 8006d82:	bf00      	nop
 8006d84:	bf00      	nop
 8006d86:	bf00      	nop
 8006d88:	bf00      	nop
 8006d8a:	bf00      	nop
 8006d8c:	bf00      	nop
 8006d8e:	bf00      	nop
 8006d90:	f011 0f10 	tst.w	r1, #16
 8006d94:	bf14      	ite	ne
 8006d96:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d9a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d9e:	6195      	str	r5, [r2, #24]
 8006da0:	bf00      	nop
 8006da2:	bf00      	nop
 8006da4:	bf00      	nop
 8006da6:	bf00      	nop
 8006da8:	bf00      	nop
 8006daa:	bf00      	nop
 8006dac:	bf00      	nop
 8006dae:	bf00      	nop
 8006db0:	bf00      	nop
 8006db2:	bf00      	nop
 8006db4:	f011 0f08 	tst.w	r1, #8
 8006db8:	bf14      	ite	ne
 8006dba:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006dbe:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006dc2:	6195      	str	r5, [r2, #24]
 8006dc4:	bf00      	nop
 8006dc6:	bf00      	nop
 8006dc8:	bf00      	nop
 8006dca:	bf00      	nop
 8006dcc:	bf00      	nop
 8006dce:	bf00      	nop
 8006dd0:	bf00      	nop
 8006dd2:	bf00      	nop
 8006dd4:	bf00      	nop
 8006dd6:	bf00      	nop
 8006dd8:	f011 0f04 	tst.w	r1, #4
 8006ddc:	bf14      	ite	ne
 8006dde:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006de2:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006de6:	6195      	str	r5, [r2, #24]
 8006de8:	bf00      	nop
 8006dea:	bf00      	nop
 8006dec:	bf00      	nop
 8006dee:	bf00      	nop
 8006df0:	bf00      	nop
 8006df2:	bf00      	nop
 8006df4:	bf00      	nop
 8006df6:	bf00      	nop
 8006df8:	bf00      	nop
 8006dfa:	bf00      	nop
 8006dfc:	f011 0f02 	tst.w	r1, #2
 8006e00:	bf14      	ite	ne
 8006e02:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006e06:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006e0a:	6195      	str	r5, [r2, #24]
 8006e0c:	bf00      	nop
 8006e0e:	bf00      	nop
 8006e10:	bf00      	nop
 8006e12:	bf00      	nop
 8006e14:	bf00      	nop
 8006e16:	bf00      	nop
 8006e18:	bf00      	nop
 8006e1a:	bf00      	nop
 8006e1c:	bf00      	nop
 8006e1e:	bf00      	nop
 8006e20:	f011 0f01 	tst.w	r1, #1
 8006e24:	bf14      	ite	ne
 8006e26:	f44f 7180 	movne.w	r1, #256	@ 0x100
 8006e2a:	f04f 7180 	moveq.w	r1, #16777216	@ 0x1000000
 8006e2e:	6191      	str	r1, [r2, #24]
 8006e30:	bf00      	nop
 8006e32:	bf00      	nop
 8006e34:	bf00      	nop
 8006e36:	bf00      	nop
 8006e38:	bf00      	nop
 8006e3a:	bf00      	nop
 8006e3c:	bf00      	nop
 8006e3e:	bf00      	nop
 8006e40:	bf00      	nop
 8006e42:	bf00      	nop
 8006e44:	3001      	adds	r0, #1
 8006e46:	2828      	cmp	r0, #40	@ 0x28
 8006e48:	f47f af6a 	bne.w	8006d20 <TIM4_IRQHandler+0x40>
 8006e4c:	f04f 7180 	mov.w	r1, #16777216	@ 0x1000000
 8006e50:	6191      	str	r1, [r2, #24]
 8006e52:	881a      	ldrh	r2, [r3, #0]
 8006e54:	3201      	adds	r2, #1
 8006e56:	b292      	uxth	r2, r2
 8006e58:	801a      	strh	r2, [r3, #0]
 8006e5a:	881a      	ldrh	r2, [r3, #0]
 8006e5c:	f5b2 7fba 	cmp.w	r2, #372	@ 0x174
 8006e60:	d309      	bcc.n	8006e76 <TIM4_IRQHandler+0x196>
 8006e62:	2100      	movs	r1, #0
 8006e64:	8019      	strh	r1, [r3, #0]
 8006e66:	68da      	ldr	r2, [r3, #12]
 8006e68:	3201      	adds	r2, #1
 8006e6a:	60da      	str	r2, [r3, #12]
 8006e6c:	689a      	ldr	r2, [r3, #8]
 8006e6e:	b112      	cbz	r2, 8006e76 <TIM4_IRQHandler+0x196>
 8006e70:	689a      	ldr	r2, [r3, #8]
 8006e72:	605a      	str	r2, [r3, #4]
 8006e74:	6099      	str	r1, [r3, #8]
 8006e76:	bd30      	pop	{r4, r5, pc}
 8006e78:	2180      	movs	r1, #128	@ 0x80
 8006e7a:	e745      	b.n	8006d08 <TIM4_IRQHandler+0x28>
 8006e7c:	40000800 	.word	0x40000800
 8006e80:	100001e4 	.word	0x100001e4
 8006e84:	40020400 	.word	0x40020400
