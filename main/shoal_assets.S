/* SPDX-License-Identifier: Apache-2.0 */
.section .rodata.shoal_assets,"a",@progbits

/* XIP consumers can access RGB565 pixels directly as aligned uint16_t. */
.macro shoal_asset name, file
    .balign 4
    .global _binary_shoal_\name\()_start
    .global _binary_shoal_\name\()_end
_binary_shoal_\name\()_start:
    .incbin "\file"
_binary_shoal_\name\()_end:
.endm

shoal_asset habitat, habitat.rgb565
shoal_asset mask, habitat-mask.bin
shoal_asset fish, fish-atlas.bin
shoal_asset riverbank, riverbank.rgb565
shoal_asset riverbank_mask, riverbank-mask.bin
shoal_asset blackwater, blackwater.rgb565
shoal_asset blackwater_mask, blackwater-mask.bin
