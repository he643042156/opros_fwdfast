/* Boot #50 memory-map test shim: set arm64 boot x0 to the FIT fdt load
 * address (0x8FC00000) and jump to the FIT kernel load address
 * (0x82000000).  Loaded at 0x85000000 (free gap between the kernel runtime
 * end 0x84850000 and the FIT source base 0x86000000). */
.text
.global _start
_start:
	movz	x0, #0x8fc0, lsl #16
	movz	x1, #0
	movz	x2, #0
	movz	x3, #0
	movz	x4, #0x8200, lsl #16
	br	x4
