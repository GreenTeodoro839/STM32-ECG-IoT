#include "drv_sdram.h"
#include "fmc.h"

#include <stddef.h>

#define SDRAM_BASE_ADDRESS ((uintptr_t)0xC0000000UL)
#define SDRAM_SIZE_BYTES (32UL * 1024U * 1024U)
#define OUTBOX_OFFSET_BYTES (256UL * 1024U)
#define OUTBOX_SIZE_BYTES (16UL * 1024U * 1024U)
#define OUTBOX_CAPACITY (OUTBOX_SIZE_BYTES / sizeof(sdram_ecg_slot_t))
#define SDRAM_COMMAND_TIMEOUT_MS 10U
#define SDRAM_MODE_CAS3_SINGLE_WRITE 0x0230U
/* 64 ms / 8192 rows at 90 MHz SDCLK, minus 20 FMC cycles. */
#define SDRAM_REFRESH_COUNT 683U

_Static_assert(sizeof(sdram_ecg_slot_t) == 120U, "Unexpected ECG slot layout");
_Static_assert(OUTBOX_OFFSET_BYTES + OUTBOX_SIZE_BYTES <= SDRAM_SIZE_BYTES,
               "Outbox exceeds SDRAM bank");

static volatile sdram_ecg_slot_t *const s_slots =
    (volatile sdram_ecg_slot_t *)(SDRAM_BASE_ADDRESS + OUTBOX_OFFSET_BYTES);
static bool s_ready;
static uint32_t s_head;
static uint32_t s_tail;
static uint32_t s_count;

static bool SendCommand(uint32_t mode, uint32_t refreshes, uint32_t mode_register)
{
  const FMC_SDRAM_CommandTypeDef command = {
    .CommandMode = mode,
    .CommandTarget = FMC_SDRAM_CMD_TARGET_BANK1,
    .AutoRefreshNumber = refreshes,
    .ModeRegisterDefinition = mode_register
  };
  /* The HAL wrapper discards the timeout returned by this LL function. */
  return FMC_SDRAM_SendCommand(hsdram1.Instance, &command, SDRAM_COMMAND_TIMEOUT_MS) == HAL_OK;
}

static uint32_t ProbePattern(uint32_t offset)
{
  return 0xB6A5743DU ^ (offset * 0x9E3779B9U);
}

static bool CheckMemory(void)
{
  volatile uint32_t *const words = (volatile uint32_t *)SDRAM_BASE_ADDRESS;
  const uint32_t last_offset = SDRAM_SIZE_BYTES - sizeof(*words);

  for (uint32_t bit = 1U; bit != 0U; bit <<= 1U) {
    words[0] = bit;
    if (words[0] != bit) {
      return false;
    }
    words[0] = ~bit;
    if (words[0] != ~bit) {
      return false;
    }
  }

  /* Distinct signatures at both ends and every address bit, including 8 MiB. */
  words[0] = ProbePattern(0U);
  words[last_offset / sizeof(*words)] = ProbePattern(last_offset);
  for (uint32_t offset = sizeof(*words); offset < SDRAM_SIZE_BYTES; offset <<= 1U) {
    words[offset / sizeof(*words)] = ProbePattern(offset);
  }
  HAL_Delay(64U);

  for (uint32_t offset = sizeof(*words); offset < SDRAM_SIZE_BYTES; offset <<= 1U) {
    if (words[offset / sizeof(*words)] != ProbePattern(offset)) {
      return false;
    }
  }
  return words[0] == ProbePattern(0U) &&
         words[last_offset / sizeof(*words)] == ProbePattern(last_offset);
}

bool Drv_SDRAM_InitAndSelfTest(void)
{
  if (!SendCommand(FMC_SDRAM_CMD_CLK_ENABLE, 1U, 0U)) {
    return false;
  }
  HAL_Delay(1U);
  s_ready = SendCommand(FMC_SDRAM_CMD_PALL, 1U, 0U) &&
            SendCommand(FMC_SDRAM_CMD_AUTOREFRESH_MODE, 8U, 0U) &&
            SendCommand(FMC_SDRAM_CMD_LOAD_MODE, 1U, SDRAM_MODE_CAS3_SINGLE_WRITE) &&
            HAL_SDRAM_ProgramRefreshRate(&hsdram1, SDRAM_REFRESH_COUNT) == HAL_OK &&
            CheckMemory();
  return s_ready;
}

static uint32_t NextIndex(uint32_t index)
{
  index++;
  return (index == OUTBOX_CAPACITY) ? 0U : index;
}

void Drv_SDRAM_PushBlock(const sdram_ecg_slot_t *slot)
{
  if (!s_ready || slot == NULL) {
    return;
  }

  /* Serialize the slot copy and cursor changes, including full-queue eviction. */
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  s_slots[s_head] = *slot;
  s_head = NextIndex(s_head);
  if (s_count == OUTBOX_CAPACITY) {
    s_tail = NextIndex(s_tail);
  } else {
    s_count++;
  }
  __set_PRIMASK(primask);
}

bool Drv_SDRAM_PeekOldest(sdram_ecg_slot_t *out_slot, uint32_t *remain_after)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  bool found = s_count != 0U && out_slot != NULL;
  if (found) {
    *out_slot = s_slots[s_tail];
  }
  if (remain_after != NULL) {
    *remain_after = found ? s_count - 1U : 0U;
  }
  __set_PRIMASK(primask);
  return found;
}

void Drv_SDRAM_AckOldest(uint32_t expected_block_seq)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  if (s_count != 0U && s_slots[s_tail].block_seq == expected_block_seq) {
    s_tail = NextIndex(s_tail);
    s_count--;
  }
  __set_PRIMASK(primask);
}

uint32_t Drv_SDRAM_GetPendingCount(void)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  uint32_t count = s_count;
  __set_PRIMASK(primask);
  return count;
}

uint32_t Drv_SDRAM_GetUsedKB(void)
{
  return (Drv_SDRAM_GetPendingCount() * sizeof(sdram_ecg_slot_t) + 1023U) / 1024U;
}
