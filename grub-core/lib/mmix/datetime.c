/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/dl.h>
#include <grub/datetime.h>
GRUB_MOD_LICENSE ("GPLv3+");
#include <grub/misc.h>

grub_err_t
grub_get_datetime (struct grub_datetime *datetime)
{
  volatile grub_uint32_t *rtc = (void *) 0x8001000010010000ULL;
  grub_uint64_t ns = grub_le_to_cpu32 (rtc[0]);
  ns |= (grub_uint64_t) grub_le_to_cpu32 (rtc[1]) << 32;
  grub_unixtime2datetime (ns / 1000000000, datetime);
  return GRUB_ERR_NONE;
}

grub_err_t
grub_set_datetime (struct grub_datetime *datetime)
{
  volatile grub_uint32_t *rtc = (void *) 0x8001000010010000ULL;
  grub_int64_t seconds;
  grub_uint64_t ns;
  if (!grub_datetime2unixtime (datetime, &seconds) || seconds < 0 ||
      (grub_uint64_t) seconds > (~0ULL / 1000000000))
    return grub_error (GRUB_ERR_BAD_ARGUMENT, "date outside MMIX RTC range");
  ns = (grub_uint64_t) seconds * 1000000000;
  rtc[1] = grub_cpu_to_le32 (ns >> 32);
  rtc[0] = grub_cpu_to_le32 (ns);
  return GRUB_ERR_NONE;
}
