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

/* Driver for WCH CH340/CH341 USB to serial adapters.  The protocol values
   come from observing USB traffic and probing real hardware.  */

#include <grub/serial.h>
#include <grub/types.h>
#include <grub/dl.h>
#include <grub/misc.h>
#include <grub/mm.h>
#include <grub/usb.h>
#include <grub/list.h>
#include <grub/usbserial.h>
#include <grub/i18n.h>

GRUB_MOD_LICENSE ("GPLv3+");

/* Vendor requests.  */
enum
  {
    GRUB_CH341_REQ_WRITE_REG = 0x9a,
    GRUB_CH341_REQ_INIT = 0xa1,
    GRUB_CH341_REQ_MODEM = 0xa4
  };

/* wValue of GRUB_CH341_REQ_WRITE_REG: two register numbers, the first
   one in the low byte; wIndex carries the two values in the same order.  */
enum
  {
    GRUB_CH341_REGS_DIVISOR = 0x1312,
    GRUB_CH341_REGS_LCR = 0x2518
  };

/* Line control register bits.  */
enum
  {
    GRUB_CH341_LCR_8BITS = 0x03,
    GRUB_CH341_LCR_STOP2 = 0x04,
    GRUB_CH341_LCR_ENABLE = 0xc0
  };

/* Modem lines are written inverted.  */
enum
  {
    GRUB_CH341_MODEM_DTR = 0x20,
    GRUB_CH341_MODEM_RTS = 0x40
  };

/* The bulk endpoints have 32 byte packets.  */
#define GRUB_CH341_MAX_PACKET		32

static const struct
{
  unsigned int speed;
  grub_uint16_t divisor;
} divisors[] =
  {
    { 2400,   0xd981 },
    { 4800,   0x6482 },
    { 9600,   0xb282 },
    { 19200,  0xd982 },
    { 38400,  0x6483 },
    { 57600,  0x9883 },
    { 115200, 0xcc83 },
    { 230400, 0xe683 }
  };

static int
get_divisor (unsigned int speed)
{
  unsigned int i;

  for (i = 0; i < ARRAY_SIZE (divisors); i++)
    if (divisors[i].speed == speed)
      return divisors[i].divisor;
  return -1;
}

static void
real_config (struct grub_serial_port *port)
{
  grub_uint8_t lcr = GRUB_CH341_LCR_ENABLE | GRUB_CH341_LCR_8BITS;
  grub_uint16_t modem;
  int divisor;

  if (port->configured)
    return;

  divisor = get_divisor (port->config.speed);
  if (divisor < 0)
    return;

  if (port->config.stop_bits == GRUB_SERIAL_STOP_BITS_2)
    lcr |= GRUB_CH341_LCR_STOP2;

  /* Active lines are zero bits.  */
  modem = (grub_uint16_t) ~(port->config.rtscts
			    ? (GRUB_CH341_MODEM_DTR | GRUB_CH341_MODEM_RTS)
			    : 0);

  grub_usb_control_msg (port->usbdev, GRUB_USB_REQTYPE_VENDOR_OUT,
			GRUB_CH341_REQ_INIT, 0, 0, 0, 0);
  grub_usb_control_msg (port->usbdev, GRUB_USB_REQTYPE_VENDOR_OUT,
			GRUB_CH341_REQ_WRITE_REG, GRUB_CH341_REGS_DIVISOR,
			divisor, 0, 0);
  grub_usb_control_msg (port->usbdev, GRUB_USB_REQTYPE_VENDOR_OUT,
			GRUB_CH341_REQ_WRITE_REG, GRUB_CH341_REGS_LCR,
			lcr, 0, 0);
  grub_usb_control_msg (port->usbdev, GRUB_USB_REQTYPE_VENDOR_OUT,
			GRUB_CH341_REQ_MODEM, modem, 0, 0, 0);

  port->configured = 1;
}

/* Pending bulk IN transfer of a port.  The transfer is kept across calls
   to ch341_hw_fetch instead of being cancelled after a short timeout: the
   adapter only sends data when it has some, and a packet that arrives
   while a read is being cancelled is acknowledged by the adapter but lost
   for GRUB.  */
struct ch341_rx
{
  struct ch341_rx *next;
  struct ch341_rx **prev;
  struct grub_serial_port *port;
  grub_usb_transfer_t transfer;
};

static struct ch341_rx *rx_list;

static struct ch341_rx *
find_rx (struct grub_serial_port *port)
{
  struct ch341_rx *rx;

  FOR_LIST_ELEMENTS (rx, rx_list)
    if (rx->port == port)
      return rx;

  rx = grub_zalloc (sizeof (*rx));
  if (!rx)
    return NULL;
  rx->port = port;
  grub_list_push (GRUB_AS_LIST_P (&rx_list), GRUB_AS_LIST (rx));
  return rx;
}

static void
ch341_hw_fini (struct grub_serial_port *port)
{
  struct ch341_rx *rx;

  FOR_LIST_ELEMENTS (rx, rx_list)
    if (rx->port == port)
      {
	grub_list_remove (GRUB_AS_LIST (rx));
	if (rx->transfer)
	  grub_usb_cancel_transfer (rx->transfer);
	grub_free (rx);
	break;
      }

  grub_usbserial_fini (port);
}

/* Fetch a key.  A read larger than the endpoint packet size does not
   complete when the device returns exactly one full packet, so the read
   size is limited to the packet size.  */
static int
ch341_hw_fetch (struct grub_serial_port *port)
{
  struct ch341_rx *rx;
  grub_usb_err_t err;
  grub_size_t actual;

  real_config (port);

  if (port->bufstart < port->bufend)
    return port->buf[port->bufstart++];

  rx = find_rx (port);
  if (!rx)
    return -1;

  if (!rx->transfer)
    {
      rx->transfer = grub_usb_bulk_read_background (port->usbdev,
						    port->in_endp,
						    GRUB_CH341_MAX_PACKET,
						    port->buf);
      if (!rx->transfer)
	return -1;
    }

  err = grub_usb_check_transfer (rx->transfer, &actual);
  if (err == GRUB_USB_ERR_WAIT)
    return -1;

  /* The transfer is released once it is no longer pending.  */
  rx->transfer = NULL;
  if (err != GRUB_USB_ERR_NONE || actual == 0)
    return -1;

  port->bufstart = 0;
  port->bufend = actual > GRUB_CH341_MAX_PACKET ? GRUB_CH341_MAX_PACKET
						: actual;

  return port->buf[port->bufstart++];
}

/* Put a character.  */
static void
ch341_hw_put (struct grub_serial_port *port, const int c)
{
  char cc = c;

  real_config (port);

  grub_usb_bulk_write (port->usbdev, port->out_endp, 1, &cc);
}

static grub_err_t
ch341_hw_configure (struct grub_serial_port *port,
		    struct grub_serial_config *config)
{
  if (get_divisor (config->speed) < 0)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("unsupported serial port speed"));

  if (config->parity != GRUB_SERIAL_PARITY_NONE)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("unsupported serial port parity"));

  if (config->stop_bits != GRUB_SERIAL_STOP_BITS_1
      && config->stop_bits != GRUB_SERIAL_STOP_BITS_2)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("unsupported serial port stop bits number"));

  if (config->word_len != 8)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("unsupported serial port word length"));

  port->config = *config;
  port->configured = 0;

  return GRUB_ERR_NONE;
}

static struct grub_serial_driver grub_ch341_driver =
  {
    .configure = ch341_hw_configure,
    .fetch = ch341_hw_fetch,
    .put = ch341_hw_put,
    .fini = ch341_hw_fini
  };

static int
grub_ch341_attach (grub_usb_device_t usbdev, int configno, int interfno)
{
  return grub_usbserial_attach (usbdev, configno, interfno,
				&grub_ch341_driver,
				GRUB_USB_SERIAL_ENDPOINT_LAST_MATCHING,
				GRUB_USB_SERIAL_ENDPOINT_LAST_MATCHING);
}

static struct grub_usb_attach_desc_devid attach_hooks[] =
  {
    {
      .vendorid = 0x1a86,
      .prodid = 0x7523,		/* CH340.  */
      .hook = grub_ch341_attach
    },
    {
      .vendorid = 0x1a86,
      .prodid = 0x5523,		/* CH341 in serial mode.  */
      .hook = grub_ch341_attach
    }
  };

GRUB_MOD_INIT(usbserial_ch341)
{
  unsigned int i;

  for (i = 0; i < ARRAY_SIZE (attach_hooks); i++)
    grub_usb_register_attach_hook_devid (&attach_hooks[i]);
}

GRUB_MOD_FINI(usbserial_ch341)
{
  unsigned int i;

  grub_serial_unregister_driver (&grub_ch341_driver);
  for (i = 0; i < ARRAY_SIZE (attach_hooks); i++)
    grub_usb_unregister_attach_hook_devid (&attach_hooks[i]);
}
