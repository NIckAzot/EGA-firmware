
D:\EGA\STM32\stm32_mda_test_new\.pio\build\ega_unified\firmware.elf:     file format elf32-littlearm


Disassembly of section .text:

08006cb0 <TIM4_IRQHandler>:
 8006cb0:	4a66      	ldr	r2, [pc, #408]	@ (8006e4c <TIM4_IRQHandler+0x19c>)
 8006cb2:	6913      	ldr	r3, [r2, #16]
 8006cb4:	f023 0302 	bic.w	r3, r3, #2
 8006cb8:	b530      	push	{r4, r5, lr}
 8006cba:	6113      	str	r3, [r2, #16]
 8006cbc:	4b64      	ldr	r3, [pc, #400]	@ (8006e50 <TIM4_IRQHandler+0x1a0>)
 8006cbe:	881a      	ldrh	r2, [r3, #0]
 8006cc0:	f5b2 7faf 	cmp.w	r2, #350	@ 0x15e
 8006cc4:	4a63      	ldr	r2, [pc, #396]	@ (8006e54 <TIM4_IRQHandler+0x1a4>)
 8006cc6:	f0c0 80bf 	bcc.w	8006e48 <TIM4_IRQHandler+0x198>
 8006cca:	8819      	ldrh	r1, [r3, #0]
 8006ccc:	f5b1 7fb5 	cmp.w	r1, #362	@ 0x16a
 8006cd0:	f200 80ba 	bhi.w	8006e48 <TIM4_IRQHandler+0x198>
 8006cd4:	f44f 0100 	mov.w	r1, #8388608	@ 0x800000
 8006cd8:	6191      	str	r1, [r2, #24]
 8006cda:	8819      	ldrh	r1, [r3, #0]
 8006cdc:	f5b1 7faf 	cmp.w	r1, #350	@ 0x15e
 8006ce0:	f080 809c 	bcs.w	8006e1c <TIM4_IRQHandler+0x16c>
 8006ce4:	6859      	ldr	r1, [r3, #4]
 8006ce6:	881c      	ldrh	r4, [r3, #0]
 8006ce8:	2528      	movs	r5, #40	@ 0x28
 8006cea:	2000      	movs	r0, #0
 8006cec:	fb05 1404 	mla	r4, r5, r4, r1
 8006cf0:	5c21      	ldrb	r1, [r4, r0]
 8006cf2:	b2c9      	uxtb	r1, r1
 8006cf4:	f011 0f80 	tst.w	r1, #128	@ 0x80
 8006cf8:	bf14      	ite	ne
 8006cfa:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006cfe:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d02:	6195      	str	r5, [r2, #24]
 8006d04:	bf00      	nop
 8006d06:	bf00      	nop
 8006d08:	bf00      	nop
 8006d0a:	bf00      	nop
 8006d0c:	bf00      	nop
 8006d0e:	bf00      	nop
 8006d10:	bf00      	nop
 8006d12:	bf00      	nop
 8006d14:	bf00      	nop
 8006d16:	bf00      	nop
 8006d18:	f011 0f40 	tst.w	r1, #64	@ 0x40
 8006d1c:	bf14      	ite	ne
 8006d1e:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d22:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d26:	6195      	str	r5, [r2, #24]
 8006d28:	bf00      	nop
 8006d2a:	bf00      	nop
 8006d2c:	bf00      	nop
 8006d2e:	bf00      	nop
 8006d30:	bf00      	nop
 8006d32:	bf00      	nop
 8006d34:	bf00      	nop
 8006d36:	bf00      	nop
 8006d38:	bf00      	nop
 8006d3a:	bf00      	nop
 8006d3c:	f011 0f20 	tst.w	r1, #32
 8006d40:	bf14      	ite	ne
 8006d42:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d46:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d4a:	6195      	str	r5, [r2, #24]
 8006d4c:	bf00      	nop
 8006d4e:	bf00      	nop
 8006d50:	bf00      	nop
 8006d52:	bf00      	nop
 8006d54:	bf00      	nop
 8006d56:	bf00      	nop
 8006d58:	bf00      	nop
 8006d5a:	bf00      	nop
 8006d5c:	bf00      	nop
 8006d5e:	bf00      	nop
 8006d60:	f011 0f10 	tst.w	r1, #16
 8006d64:	bf14      	ite	ne
 8006d66:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d6a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d6e:	6195      	str	r5, [r2, #24]
 8006d70:	bf00      	nop
 8006d72:	bf00      	nop
 8006d74:	bf00      	nop
 8006d76:	bf00      	nop
 8006d78:	bf00      	nop
 8006d7a:	bf00      	nop
 8006d7c:	bf00      	nop
 8006d7e:	bf00      	nop
 8006d80:	bf00      	nop
 8006d82:	bf00      	nop
 8006d84:	f011 0f08 	tst.w	r1, #8
 8006d88:	bf14      	ite	ne
 8006d8a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d8e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d92:	6195      	str	r5, [r2, #24]
 8006d94:	bf00      	nop
 8006d96:	bf00      	nop
 8006d98:	bf00      	nop
 8006d9a:	bf00      	nop
 8006d9c:	bf00      	nop
 8006d9e:	bf00      	nop
 8006da0:	bf00      	nop
 8006da2:	bf00      	nop
 8006da4:	bf00      	nop
 8006da6:	bf00      	nop
 8006da8:	f011 0f04 	tst.w	r1, #4
 8006dac:	bf14      	ite	ne
 8006dae:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006db2:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006db6:	6195      	str	r5, [r2, #24]
 8006db8:	bf00      	nop
 8006dba:	bf00      	nop
 8006dbc:	bf00      	nop
 8006dbe:	bf00      	nop
 8006dc0:	bf00      	nop
 8006dc2:	bf00      	nop
 8006dc4:	bf00      	nop
 8006dc6:	bf00      	nop
 8006dc8:	bf00      	nop
 8006dca:	bf00      	nop
 8006dcc:	f011 0f02 	tst.w	r1, #2
 8006dd0:	bf14      	ite	ne
 8006dd2:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006dd6:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006dda:	6195      	str	r5, [r2, #24]
 8006ddc:	bf00      	nop
 8006dde:	bf00      	nop
 8006de0:	bf00      	nop
 8006de2:	bf00      	nop
 8006de4:	bf00      	nop
 8006de6:	bf00      	nop
 8006de8:	bf00      	nop
 8006dea:	bf00      	nop
 8006dec:	bf00      	nop
 8006dee:	bf00      	nop
 8006df0:	f011 0f01 	tst.w	r1, #1
 8006df4:	bf14      	ite	ne
 8006df6:	f44f 7180 	movne.w	r1, #256	@ 0x100
 8006dfa:	f04f 7180 	moveq.w	r1, #16777216	@ 0x1000000
 8006dfe:	6191      	str	r1, [r2, #24]
 8006e00:	bf00      	nop
 8006e02:	bf00      	nop
 8006e04:	bf00      	nop
 8006e06:	bf00      	nop
 8006e08:	bf00      	nop
 8006e0a:	bf00      	nop
 8006e0c:	bf00      	nop
 8006e0e:	bf00      	nop
 8006e10:	bf00      	nop
 8006e12:	bf00      	nop
 8006e14:	3001      	adds	r0, #1
 8006e16:	2828      	cmp	r0, #40	@ 0x28
 8006e18:	f47f af6a 	bne.w	8006cf0 <TIM4_IRQHandler+0x40>
 8006e1c:	f04f 7180 	mov.w	r1, #16777216	@ 0x1000000
 8006e20:	6191      	str	r1, [r2, #24]
 8006e22:	881a      	ldrh	r2, [r3, #0]
 8006e24:	3201      	adds	r2, #1
 8006e26:	b292      	uxth	r2, r2
 8006e28:	801a      	strh	r2, [r3, #0]
 8006e2a:	881a      	ldrh	r2, [r3, #0]
 8006e2c:	f5b2 7fba 	cmp.w	r2, #372	@ 0x174
 8006e30:	d309      	bcc.n	8006e46 <TIM4_IRQHandler+0x196>
 8006e32:	2100      	movs	r1, #0
 8006e34:	8019      	strh	r1, [r3, #0]
 8006e36:	68da      	ldr	r2, [r3, #12]
 8006e38:	3201      	adds	r2, #1
 8006e3a:	60da      	str	r2, [r3, #12]
 8006e3c:	689a      	ldr	r2, [r3, #8]
 8006e3e:	b112      	cbz	r2, 8006e46 <TIM4_IRQHandler+0x196>
 8006e40:	689a      	ldr	r2, [r3, #8]
 8006e42:	605a      	str	r2, [r3, #4]
 8006e44:	6099      	str	r1, [r3, #8]
 8006e46:	bd30      	pop	{r4, r5, pc}
 8006e48:	2180      	movs	r1, #128	@ 0x80
 8006e4a:	e745      	b.n	8006cd8 <TIM4_IRQHandler+0x28>
 8006e4c:	40000800 	.word	0x40000800
 8006e50:	100001e4 	.word	0x100001e4
 8006e54:	40020400 	.word	0x40020400
