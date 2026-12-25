
D:\EGA\STM32\stm32_mda_test_new\.pio\build\ega_unified\firmware.elf:     file format elf32-littlearm


Disassembly of section .text:

08006cb8 <TIM4_IRQHandler>:
 8006cb8:	4a66      	ldr	r2, [pc, #408]	@ (8006e54 <TIM4_IRQHandler+0x19c>)
 8006cba:	6913      	ldr	r3, [r2, #16]
 8006cbc:	f023 0302 	bic.w	r3, r3, #2
 8006cc0:	b530      	push	{r4, r5, lr}
 8006cc2:	6113      	str	r3, [r2, #16]
 8006cc4:	4b64      	ldr	r3, [pc, #400]	@ (8006e58 <TIM4_IRQHandler+0x1a0>)
 8006cc6:	881a      	ldrh	r2, [r3, #0]
 8006cc8:	f5b2 7faf 	cmp.w	r2, #350	@ 0x15e
 8006ccc:	4a63      	ldr	r2, [pc, #396]	@ (8006e5c <TIM4_IRQHandler+0x1a4>)
 8006cce:	f0c0 80bf 	bcc.w	8006e50 <TIM4_IRQHandler+0x198>
 8006cd2:	8819      	ldrh	r1, [r3, #0]
 8006cd4:	f5b1 7fb5 	cmp.w	r1, #362	@ 0x16a
 8006cd8:	f200 80ba 	bhi.w	8006e50 <TIM4_IRQHandler+0x198>
 8006cdc:	f44f 0100 	mov.w	r1, #8388608	@ 0x800000
 8006ce0:	6191      	str	r1, [r2, #24]
 8006ce2:	8819      	ldrh	r1, [r3, #0]
 8006ce4:	f5b1 7faf 	cmp.w	r1, #350	@ 0x15e
 8006ce8:	f080 809c 	bcs.w	8006e24 <TIM4_IRQHandler+0x16c>
 8006cec:	6859      	ldr	r1, [r3, #4]
 8006cee:	881c      	ldrh	r4, [r3, #0]
 8006cf0:	2528      	movs	r5, #40	@ 0x28
 8006cf2:	2000      	movs	r0, #0
 8006cf4:	fb05 1404 	mla	r4, r5, r4, r1
 8006cf8:	5c21      	ldrb	r1, [r4, r0]
 8006cfa:	b2c9      	uxtb	r1, r1
 8006cfc:	f011 0f80 	tst.w	r1, #128	@ 0x80
 8006d00:	bf14      	ite	ne
 8006d02:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d06:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d0a:	6195      	str	r5, [r2, #24]
 8006d0c:	bf00      	nop
 8006d0e:	bf00      	nop
 8006d10:	bf00      	nop
 8006d12:	bf00      	nop
 8006d14:	bf00      	nop
 8006d16:	bf00      	nop
 8006d18:	bf00      	nop
 8006d1a:	bf00      	nop
 8006d1c:	bf00      	nop
 8006d1e:	bf00      	nop
 8006d20:	f011 0f40 	tst.w	r1, #64	@ 0x40
 8006d24:	bf14      	ite	ne
 8006d26:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d2a:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d2e:	6195      	str	r5, [r2, #24]
 8006d30:	bf00      	nop
 8006d32:	bf00      	nop
 8006d34:	bf00      	nop
 8006d36:	bf00      	nop
 8006d38:	bf00      	nop
 8006d3a:	bf00      	nop
 8006d3c:	bf00      	nop
 8006d3e:	bf00      	nop
 8006d40:	bf00      	nop
 8006d42:	bf00      	nop
 8006d44:	f011 0f20 	tst.w	r1, #32
 8006d48:	bf14      	ite	ne
 8006d4a:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d4e:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d52:	6195      	str	r5, [r2, #24]
 8006d54:	bf00      	nop
 8006d56:	bf00      	nop
 8006d58:	bf00      	nop
 8006d5a:	bf00      	nop
 8006d5c:	bf00      	nop
 8006d5e:	bf00      	nop
 8006d60:	bf00      	nop
 8006d62:	bf00      	nop
 8006d64:	bf00      	nop
 8006d66:	bf00      	nop
 8006d68:	f011 0f10 	tst.w	r1, #16
 8006d6c:	bf14      	ite	ne
 8006d6e:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d72:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d76:	6195      	str	r5, [r2, #24]
 8006d78:	bf00      	nop
 8006d7a:	bf00      	nop
 8006d7c:	bf00      	nop
 8006d7e:	bf00      	nop
 8006d80:	bf00      	nop
 8006d82:	bf00      	nop
 8006d84:	bf00      	nop
 8006d86:	bf00      	nop
 8006d88:	bf00      	nop
 8006d8a:	bf00      	nop
 8006d8c:	f011 0f08 	tst.w	r1, #8
 8006d90:	bf14      	ite	ne
 8006d92:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006d96:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006d9a:	6195      	str	r5, [r2, #24]
 8006d9c:	bf00      	nop
 8006d9e:	bf00      	nop
 8006da0:	bf00      	nop
 8006da2:	bf00      	nop
 8006da4:	bf00      	nop
 8006da6:	bf00      	nop
 8006da8:	bf00      	nop
 8006daa:	bf00      	nop
 8006dac:	bf00      	nop
 8006dae:	bf00      	nop
 8006db0:	f011 0f04 	tst.w	r1, #4
 8006db4:	bf14      	ite	ne
 8006db6:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006dba:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006dbe:	6195      	str	r5, [r2, #24]
 8006dc0:	bf00      	nop
 8006dc2:	bf00      	nop
 8006dc4:	bf00      	nop
 8006dc6:	bf00      	nop
 8006dc8:	bf00      	nop
 8006dca:	bf00      	nop
 8006dcc:	bf00      	nop
 8006dce:	bf00      	nop
 8006dd0:	bf00      	nop
 8006dd2:	bf00      	nop
 8006dd4:	f011 0f02 	tst.w	r1, #2
 8006dd8:	bf14      	ite	ne
 8006dda:	f44f 7580 	movne.w	r5, #256	@ 0x100
 8006dde:	f04f 7580 	moveq.w	r5, #16777216	@ 0x1000000
 8006de2:	6195      	str	r5, [r2, #24]
 8006de4:	bf00      	nop
 8006de6:	bf00      	nop
 8006de8:	bf00      	nop
 8006dea:	bf00      	nop
 8006dec:	bf00      	nop
 8006dee:	bf00      	nop
 8006df0:	bf00      	nop
 8006df2:	bf00      	nop
 8006df4:	bf00      	nop
 8006df6:	bf00      	nop
 8006df8:	f011 0f01 	tst.w	r1, #1
 8006dfc:	bf14      	ite	ne
 8006dfe:	f44f 7180 	movne.w	r1, #256	@ 0x100
 8006e02:	f04f 7180 	moveq.w	r1, #16777216	@ 0x1000000
 8006e06:	6191      	str	r1, [r2, #24]
 8006e08:	bf00      	nop
 8006e0a:	bf00      	nop
 8006e0c:	bf00      	nop
 8006e0e:	bf00      	nop
 8006e10:	bf00      	nop
 8006e12:	bf00      	nop
 8006e14:	bf00      	nop
 8006e16:	bf00      	nop
 8006e18:	bf00      	nop
 8006e1a:	bf00      	nop
 8006e1c:	3001      	adds	r0, #1
 8006e1e:	2828      	cmp	r0, #40	@ 0x28
 8006e20:	f47f af6a 	bne.w	8006cf8 <TIM4_IRQHandler+0x40>
 8006e24:	f04f 7180 	mov.w	r1, #16777216	@ 0x1000000
 8006e28:	6191      	str	r1, [r2, #24]
 8006e2a:	881a      	ldrh	r2, [r3, #0]
 8006e2c:	3201      	adds	r2, #1
 8006e2e:	b292      	uxth	r2, r2
 8006e30:	801a      	strh	r2, [r3, #0]
 8006e32:	881a      	ldrh	r2, [r3, #0]
 8006e34:	f5b2 7fba 	cmp.w	r2, #372	@ 0x174
 8006e38:	d309      	bcc.n	8006e4e <TIM4_IRQHandler+0x196>
 8006e3a:	2100      	movs	r1, #0
 8006e3c:	8019      	strh	r1, [r3, #0]
 8006e3e:	68da      	ldr	r2, [r3, #12]
 8006e40:	3201      	adds	r2, #1
 8006e42:	60da      	str	r2, [r3, #12]
 8006e44:	689a      	ldr	r2, [r3, #8]
 8006e46:	b112      	cbz	r2, 8006e4e <TIM4_IRQHandler+0x196>
 8006e48:	689a      	ldr	r2, [r3, #8]
 8006e4a:	605a      	str	r2, [r3, #4]
 8006e4c:	6099      	str	r1, [r3, #8]
 8006e4e:	bd30      	pop	{r4, r5, pc}
 8006e50:	2180      	movs	r1, #128	@ 0x80
 8006e52:	e745      	b.n	8006ce0 <TIM4_IRQHandler+0x28>
 8006e54:	40000800 	.word	0x40000800
 8006e58:	100001e4 	.word	0x100001e4
 8006e5c:	40020400 	.word	0x40020400
