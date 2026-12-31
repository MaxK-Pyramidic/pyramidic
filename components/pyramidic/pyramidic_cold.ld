/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright (c) 2026 MaxK */
/* Guarantee .flash.text.cold.literal precedes .flash.text.cold in Flash IROM
 * (right at _etext, never IRAM). ldgen sorts ".flash.text.cold" ahead of
 * ".flash.text.cold.literal" alphabetically, and orphan placement flips if a
 * literal-less cold object appears first. */
SECTIONS {
  .pyramidic.cold ALIGN(_etext, 4) : {
    *(.flash.text.cold.literal)
    *(.flash.text.cold)
  }
} INSERT AFTER .flash.text;
