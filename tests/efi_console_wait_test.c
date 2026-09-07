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

/* Exercise the terminal wait callback with mocked EFI boot services.  */

#include <stdio.h>
#include <stdlib.h>
#include <grub/efi/console.h>
#include <grub/efi/efi.h>
#include <grub/kernel.h>
#include <grub/misc.h>
#include <grub/term.h>
#include <grub/test.h>

grub_efi_system_table_t *grub_efi_system_table;
int grub_efi_is_finished;

static grub_term_input_t console_input;
static int created, armed, waited, closed, reads, pending, wake_index;
static int pending_on_wake;
static int network_polls, usb_polls, ready_after;
static grub_efi_status_t create_status, timer_status, wait_status, close_status;
static grub_efi_event_t key_event = (grub_efi_event_t) 1;
static grub_efi_event_t timer_event = (grub_efi_event_t) 2;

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

void *
grub_efi_open_protocol (grub_efi_handle_t handle __attribute__ ((unused)),
			grub_guid_t *protocol __attribute__ ((unused)),
			grub_efi_uint32_t attributes __attribute__ ((unused)))
{
  return NULL;
}

static grub_efi_status_t __grub_efi_api
mock_create_event (grub_efi_uint32_t type, grub_efi_tpl_t tpl,
		   void (__grub_efi_api *notify) (grub_efi_event_t, void *),
		   void *context, grub_efi_event_t *event)
{
  grub_test_assert (type == GRUB_EFI_EVT_TIMER, NULL);
  grub_test_assert (tpl == GRUB_EFI_TPL_APPLICATION, NULL);
  grub_test_assert (notify == NULL && context == NULL, NULL);
  created++;
  if (create_status == GRUB_EFI_SUCCESS)
    *event = timer_event;
  return create_status;
}

static grub_efi_status_t __grub_efi_api
mock_set_timer (grub_efi_event_t event, grub_efi_timer_delay_t type,
		grub_efi_uint64_t duration)
{
  grub_test_assert (event == timer_event, NULL);
  grub_test_assert (type == GRUB_EFI_TIMER_RELATIVE, NULL);
  grub_test_assert (duration == 200000, NULL);
  armed++;
  return timer_status;
}

static grub_efi_status_t __grub_efi_api
mock_wait_for_event (grub_efi_uintn_t n, grub_efi_event_t *events,
		     grub_efi_uintn_t *index)
{
  grub_test_assert (n == 2, NULL);
  grub_test_assert (events[0] == key_event && events[1] == timer_event, NULL);
  waited++;
  if (wait_status == GRUB_EFI_SUCCESS)
    {
      *index = wake_index;
      pending += pending_on_wake;
    }
  return wait_status;
}

static grub_efi_status_t __grub_efi_api
mock_close_event (grub_efi_event_t event)
{
  grub_test_assert (event == timer_event, NULL);
  closed++;
  return close_status;
}

static grub_efi_status_t __grub_efi_api
mock_read_key (grub_efi_simple_input_interface_t *this __attribute__ ((unused)),
	       grub_efi_input_key_t *key)
{
  reads++;
  if (ready_after && reads == ready_after)
    pending++;
  if (!pending)
    return GRUB_EFI_NOT_READY;
  pending--;
  key->scan_code = 0;
  key->unicode_char = 'x';
  return GRUB_EFI_SUCCESS;
}

static grub_efi_status_t __grub_efi_api
mock_read_key_ex (grub_efi_simple_text_input_ex_interface_t *this
		  __attribute__ ((unused)), grub_efi_key_data_t *key_data)
{
  grub_memset (key_data, 0, sizeof (*key_data));
  return mock_read_key (NULL, &key_data->key);
}

static void
mock_poll_usb (int wait __attribute__ ((unused)))
{
  usb_polls++;
}

static void
mock_poll_network (void)
{
  network_polls++;
}

static int
mock_getkey (struct grub_term_input *term __attribute__ ((unused)))
{
  grub_efi_input_key_t key;

  if (mock_read_key (NULL, &key) == GRUB_EFI_SUCCESS)
    return key.unicode_char;
  return GRUB_TERM_NO_KEY;
}

static void
print_test_output (const char *str)
{
  fputs (str, stdout);
}

static grub_efi_boot_services_t boot_services =
  {
    .create_event = mock_create_event,
    .set_timer = mock_set_timer,
    .wait_for_event = mock_wait_for_event,
    .close_event = mock_close_event
  };

static grub_efi_simple_input_interface_t input =
  {
    .read_key_stroke = mock_read_key
  };

static grub_efi_system_table_t system_table =
  {
    .boot_services = &boot_services,
    .con_in = &input
  };

static void
reset_test (void)
{
  /* Registration reinitializes the static console and terminal list links.  */
  if (console_input)
    console_input->data = NULL;
  grub_term_inputs = NULL;
  grub_term_inputs_disabled = NULL;
  grub_term_outputs = NULL;
  grub_term_outputs_disabled = NULL;
  grub_efi_system_table = &system_table;
  system_table.con_in = &input;
  grub_efi_is_finished = 0;
  grub_term_poll_usb = NULL;
  grub_net_poll_cards_idle = NULL;
  input.wait_for_key = key_event;
  created = armed = waited = closed = reads = pending = wake_index = 0;
  pending_on_wake = 1;
  network_polls = usb_polls = ready_after = 0;
  create_status = timer_status = wait_status = close_status = GRUB_EFI_SUCCESS;
  grub_console_init ();
  console_input = grub_term_inputs;
  grub_xputs = print_test_output;
}

static void
check_events (void)
{
  grub_efi_simple_text_input_ex_interface_t extended =
    {
      .read_key_stroke = mock_read_key_ex,
      .wait_for_key = (grub_efi_event_t) 3
    };

  reset_test ();
  grub_test_assert (console_input->wait (console_input), NULL);
  grub_test_assert (created == 1 && armed == 1 && waited == 1 && closed == 1,
		    NULL);

  reset_test ();
  wake_index = 1;
  grub_test_assert (console_input->wait (console_input), NULL);
  grub_test_assert (waited == 1 && closed == 1, NULL);

  reset_test ();
  key_event = extended.wait_for_key;
  console_input->data = &extended;
  grub_test_assert (console_input->wait (console_input), NULL);
  grub_test_assert (waited == 1 && closed == 1, NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 1 && reads == 1, NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 2 && closed == 2 && reads == 3, NULL);
  key_event = (grub_efi_event_t) 1;

  reset_test ();
  system_table.con_in = NULL;
  grub_test_assert (!console_input->wait (console_input), NULL);
  grub_test_assert (created == 0, NULL);

  reset_test ();
  input.wait_for_key = NULL;
  grub_test_assert (!console_input->wait (console_input), NULL);
  grub_test_assert (created == 0, NULL);

  reset_test ();
  grub_efi_is_finished = 1;
  grub_efi_system_table = NULL;
  grub_test_assert (!console_input->wait (console_input), NULL);
  grub_test_assert (created == 0, NULL);
}

static void
check_failures (void)
{
  unsigned int failure;

  for (failure = 0; failure < 4; failure++)
    {
      reset_test ();
      switch (failure)
	{
	case 0:
	  create_status = GRUB_EFI_OUT_OF_RESOURCES;
	  break;
	case 1:
	  timer_status = GRUB_EFI_DEVICE_ERROR;
	  break;
	case 2:
	  wait_status = GRUB_EFI_UNSUPPORTED;
	  break;
	case 3:
	  close_status = GRUB_EFI_DEVICE_ERROR;
	  break;
	}
      /* A failed close does not undo the successful wait.  */
      grub_test_assert (console_input->wait (console_input) == (failure == 3),
			NULL);
      grub_test_assert (created == 1 && closed == (failure != 0), NULL);
      grub_test_assert (waited == (failure >= 2), NULL);
      grub_test_assert (!console_input->wait (console_input), NULL);
      grub_test_assert (created == 1, "Failed services must not be retried");

      /* The blocking reader must still make progress by polling.  */
      pending = 0;
      ready_after = 3;
      grub_test_assert (grub_getkey () == 'x', NULL);
      grub_test_assert (created == 1 && reads == 3, NULL);

      create_status = timer_status = GRUB_EFI_SUCCESS;
      wait_status = close_status = GRUB_EFI_SUCCESS;
      grub_test_assert (console_input->init (console_input) == GRUB_ERR_NONE,
			NULL);
      grub_test_assert (console_input->wait (console_input), NULL);
      grub_test_assert (created == 2,
			"Reinitializing input should retry waiting");
    }
}

static void
check_input_loop (void)
{
  struct grub_term_input other =
    {
      .name = "test",
      .getkey = mock_getkey
    };

  reset_test ();
  grub_test_assert (grub_getkey_noblock () == GRUB_TERM_NO_KEY, NULL);
  grub_test_assert (created == 0, "Nonblocking reads must never wait");

  reset_test ();
  pending = 3;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 0 && reads == 3, NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 1 && closed == 1 && reads == 5, NULL);
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 2 && closed == 2 && reads == 7, NULL);

  reset_test ();
  grub_net_poll_cards_idle = mock_poll_network;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 1 && network_polls == 2, NULL);

  /* Timer-only wakes must keep polling even when no key event signals.  */
  reset_test ();
  grub_net_poll_cards_idle = mock_poll_network;
  wake_index = 1;
  pending_on_wake = 0;
  ready_after = 3;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (waited == 2 && closed == 2 && network_polls == 3, NULL);

  reset_test ();
  grub_term_poll_usb = mock_poll_usb;
  ready_after = 3;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (created == 0 && usb_polls == 3, NULL);

  reset_test ();
  console_input->next = &other;
  ready_after = 3;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (created == 0, NULL);

  reset_test ();
  grub_term_inputs = &other;
  ready_after = 3;
  grub_test_assert (grub_getkey () == 'x', NULL);
  grub_test_assert (created == 0, NULL);
}

static void
console_wait_test (void)
{
  check_events ();
  check_failures ();
  check_input_loop ();
  reset_test ();
  grub_console_fini ();
}

GRUB_UNIT_TEST ("efi_console_wait_test", console_wait_test);
