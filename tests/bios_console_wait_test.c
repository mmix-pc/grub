/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026  Free Software Foundation, Inc.
 *
 *  GRUB is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  GRUB is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GRUB.  If not, see <http://www.gnu.org/licenses/>.
 */

/* Exercise BIOS console waiting with a replacement interrupt function.  */

#include <stdio.h>
#include <stdlib.h>
#include <grub/i386/pc/console.h>
#include <grub/i386/pc/int.h>
#include <grub/kernel.h>
#include <grub/misc.h>
#include <grub/term.h>
#include <grub/test.h>

static grub_term_input_t console_input;
static int waits, checks, reads, pending, ready_after;
static int network_polls, usb_polls;
static grub_uint8_t wait_error;

/* Do not link the utility console stubs: this test uses kern/term.c.  */
int
grub_err_printf (const char *fmt, ...)
{
  va_list ap;
  int ret;

  va_start (ap, fmt);
  ret = vfprintf (stderr, fmt, ap);
  va_end (ap);
  return ret;
}

void
grub_exit (void)
{
  abort ();
}

void
grub_bios_interrupt (grub_uint8_t intno, struct grub_bios_int_registers *regs)
{
  if (intno == 0x15)
    {
      grub_test_assert (regs->eax == 0x8600, "Incorrect BIOS wait function");
      grub_test_assert (regs->ecx == 0 && regs->edx == 20000,
			"Incorrect BIOS wait duration");
      grub_test_assert (regs->flags == (GRUB_CPU_INT_FLAGS_INTERRUPT
				       | GRUB_CPU_INT_FLAGS_CARRY),
			"Interrupts and carry must be set before waiting");
      waits++;
      regs->eax = wait_error << 8;
      if (wait_error)
	regs->flags |= GRUB_CPU_INT_FLAGS_CARRY;
      else
	regs->flags &= ~GRUB_CPU_INT_FLAGS_CARRY;
      return;
    }

  grub_test_assert (intno == 0x16, "Unexpected BIOS interrupt %#x", intno);
  if (regs->eax == 0x0100)
    {
      checks++;
      if (ready_after && checks == ready_after)
	pending++;
      if (pending)
	regs->flags &= ~GRUB_CPU_INT_FLAGS_ZERO;
      else
	regs->flags |= GRUB_CPU_INT_FLAGS_ZERO;
    }
  else
    {
      grub_test_assert (regs->eax == 0 && pending > 0,
			"Read must follow a successful key check");
      reads++;
      pending--;
      regs->eax = 'x';
    }
}

static void
mock_poll_network (void)
{
  network_polls++;
}

static void
mock_poll_usb (int wait __attribute__ ((unused)))
{
  usb_polls++;
}

static int
mock_getkey (struct grub_term_input *term __attribute__ ((unused)))
{
  return GRUB_TERM_NO_KEY;
}

static void
print_test_output (const char *str)
{
  fputs (str, stdout);
}

static void
reset_test (void)
{
  grub_term_inputs = NULL;
  grub_term_inputs_disabled = NULL;
  grub_term_outputs = NULL;
  grub_term_outputs_disabled = NULL;
  grub_term_poll_usb = NULL;
  grub_net_poll_cards_idle = NULL;
  waits = checks = reads = pending = ready_after = 0;
  network_polls = usb_polls = 0;
  wait_error = 0;
  grub_console_init ();
  console_input = grub_term_inputs;
  grub_xputs = print_test_output;
}

static void
check_wait (void)
{
  reset_test ();
  pending = 1;
  grub_test_assert (console_input->wait (console_input),
		    "Unexpected wait result");
  grub_test_assert (console_input->wait (console_input),
		    "Unexpected wait result");
  grub_test_assert (waits == 2 && pending == 1 && reads == 0 && checks == 0,
		    "Waiting must not consume input");

  reset_test ();
  pending = 3;
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (waits == 0 && reads == 3 && pending == 0,
		    "Buffered input must not wait");

  reset_test ();
  ready_after = 3;
  grub_net_poll_cards_idle = mock_poll_network;
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (waits == 2 && network_polls == 3 && reads == 1,
		    "Timed waits must allow network polling");
}

static void
check_failures (void)
{
  const grub_uint8_t errors[] = { 0x83, 0x86 };
  unsigned int i;

  for (i = 0; i < ARRAY_SIZE (errors); i++)
    {
      reset_test ();
      wait_error = errors[i];
      grub_test_assert (!console_input->wait (console_input),
			"Unexpected wait result");
      wait_error = 0;
      grub_test_assert (!console_input->wait (console_input),
			"Unexpected wait result");
      grub_test_assert (waits == 1, "Failed waits must not be retried");

      ready_after = 3;
      grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
      grub_test_assert (waits == 1 && checks == 3 && reads == 1,
			"Input must still work after a failed wait");

      /* Reactivating input must reset the failure, without global init.  */
      grub_term_unregister_input (console_input);
      grub_term_register_input_active ("console", console_input);
      grub_test_assert (console_input->wait (console_input),
			"Unexpected wait result");
      grub_test_assert (waits == 2, "Reactivating input should retry waiting");
    }
}

static void
check_guards (void)
{
  struct grub_term_input other =
    {
      .name = "test",
      .getkey = mock_getkey
    };

  reset_test ();
  grub_test_assert (grub_getkey_noblock () == GRUB_TERM_NO_KEY,
		    "No key should be available");
  grub_test_assert (waits == 0, "Nonblocking reads must never wait");

  reset_test ();
  ready_after = 3;
  grub_term_poll_usb = mock_poll_usb;
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (waits == 0 && usb_polls == 3,
		    "Native USB polling must prevent waits");

  reset_test ();
  ready_after = 3;
  console_input->next = &other;
  grub_test_assert (grub_getkey () == 'x', "Expected keyboard input");
  grub_test_assert (waits == 0, "Multiple input terminals must not wait");
}

static void
console_wait_test (void)
{
  check_wait ();
  check_failures ();
  check_guards ();
  reset_test ();
  grub_console_fini ();
}

GRUB_UNIT_TEST ("bios_console_wait_test", console_wait_test);
