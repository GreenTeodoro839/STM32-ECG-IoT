#ifndef DRV_SDRAM_H
#define DRV_SDRAM_H

#include <stdbool.h>
#include <stdint.h>

#define SDRAM_ECG_SAMPLES_PER_BLOCK 50U

typedef struct {
  uint32_t block_seq;
  uint32_t orig_tick_ms;
  uint8_t hr;
  uint8_t rhythm_code;
  uint8_t sqi;
  uint8_t ecg_flags;
  uint16_t rr_ms;
  uint16_t beat_count;
  uint16_t sample_count;
  uint16_t samples[SDRAM_ECG_SAMPLES_PER_BLOCK];
  uint16_t slot_crc16;  /* Optional caller-supplied checksum; zero if unused. */
} sdram_ecg_slot_t;

/* Call once after MX_FMC_Init(), before starting the scheduler. */
bool Drv_SDRAM_InitAndSelfTest(void);

/* Task APIs. Push overwrites the oldest block when the outbox is full. */
void Drv_SDRAM_PushBlock(const sdram_ecg_slot_t *slot);
/* remain_after optionally receives the count behind the copied block. */
bool Drv_SDRAM_PeekOldest(sdram_ecg_slot_t *out_slot, uint32_t *remain_after);
/* An ACK for a block already overwritten or released has no effect. */
void Drv_SDRAM_AckOldest(uint32_t expected_block_seq);
uint32_t Drv_SDRAM_GetPendingCount(void);
/* Number of occupied KiB, rounded up. */
uint32_t Drv_SDRAM_GetUsedKB(void);

#endif
