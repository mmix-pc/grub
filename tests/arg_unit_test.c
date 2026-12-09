/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026 Free Software Foundation, Inc.
 *
 *  GRUB is free software: you can redistribute it and/or modify it under the
 *  terms of the GNU General Public License as published by the Free Software
 *  Foundation, either version 3 of the License, or (at your option) any later
 *  version.
 *
 *  GRUB is distributed in the hope that it will be useful, but WITHOUT ANY
 *  WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 *  FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 *  details.
 *
 *  You should have received a copy of the GNU General Public License along with
 *  GRUB.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <grub/extcmd.h>
#include <grub/mm.h>
#include <grub/test.h>

static void
arg_test (void)
{
  static const struct grub_arg_option options[] =
    {
      {"value", 'v', 0, "Required value.", "value", ARG_TYPE_STRING},
      {"optional", 'o', GRUB_ARG_OPTION_OPTIONAL, "Optional value.",
       "value", ARG_TYPE_STRING},
      {"flag", 'f', 0, "Flag.", 0, ARG_TYPE_NONE},
      {0, 0, 0, 0, 0, 0}
    };
  struct grub_command command = { .name = "arg_test" };
  struct grub_extcmd extcmd = { .cmd = &command, .options = options };
  struct grub_arg_list state[3] = {0};
  char value_option[] = "--value";
  char optional_option[] = "--optional";
  char flag_option[] = "--flag";
  char unknown_option[] = "--unknown";
  char value[] = "text";
  char attached_option[] = "--value=text";
  /* These counted argument vectors deliberately have no NULL sentinel.  */
  char *missing[] = { value_option };
  char *optional[] = { optional_option };
  char *flag[] = { flag_option };
  char *unknown[] = { unknown_option };
  char *separate[] = { value_option, value };
  char *attached[] = { attached_option };
  char **args = NULL;
  int argc = 0;
  int ret;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (missing), missing, state,
                        &args, &argc);
  grub_test_assert (!ret && grub_errno == GRUB_ERR_BAD_ARGUMENT,
                    "missing long option value was accepted");
  grub_errno = GRUB_ERR_NONE;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (unknown), unknown, state,
                        &args, &argc);
  grub_test_assert (!ret && grub_errno == GRUB_ERR_BAD_ARGUMENT,
                    "unknown long option was accepted");
  grub_errno = GRUB_ERR_NONE;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (optional), optional, state,
                        &args, &argc);
  grub_test_assert (ret && argc == 0 && state[1].set && !state[1].arg,
                    "optional long option without a value was rejected");
  grub_free (args);
  args = NULL;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (flag), flag, state,
                        &args, &argc);
  grub_test_assert (ret && argc == 0 && state[2].set && !state[2].arg,
                    "long flag was rejected");
  grub_free (args);
  args = NULL;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (separate), separate, state,
                        &args, &argc);
  grub_test_assert (ret && argc == 0 && state[0].set &&
                    state[0].arg == separate[1],
                    "separate long option value was not consumed");
  grub_free (args);
  args = NULL;
  state[0].set = 0;
  state[0].arg = NULL;

  ret = grub_arg_parse (&extcmd, ARRAY_SIZE (attached), attached, state,
                        &args, &argc);
  grub_test_assert (ret && argc == 0 && state[0].set &&
                    state[0].arg == attached[0] + sizeof ("--value=") - 1,
                    "attached long option value was not consumed");
  grub_free (args);
}

GRUB_UNIT_TEST ("arg_unit_test", arg_test);
