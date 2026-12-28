#!/bin/bash
# A full-screen menu like those of switches and controllers, for the screenshots.
printf '\033[2J\033[H\033[44;97m%-53s\033[0m\r\n' ' DEMO CONTROLLER        Ports         admin@panel'
printf '┌──────┬────────┬───────┬─────────────────┐\r\n│ \033[1mPort\033[0m │ \033[1mLink\033[0m   │ \033[1mSpeed\033[0m │ \033[1mName\033[0m            │\r\n├──────┼────────┼───────┼─────────────────┤\r\n'
while read -r p l s n; do
  c=32; [ "$l" = down ] && c=31
  printf '│ %-4s │ \033[%sm%-6s\033[0m │ %-5s │ %-15s │\r\n' "$p" $c "$l" "$s" "$n"
done <<< $'1 up 1000 uplink\n2 up 100 plc-1\n3 down - spare\n4 up 100 hmi'
printf '└──────┴────────┴───────┴─────────────────┘\r\n Load \033[32m████████\033[33m███\033[31m▌\033[90m░░░░░░░░\033[0m 57 %%\r\n'
printf ' \033[7m F1 Help \033[0m \033[7m F3 Edit \033[0m \033[7m F10 Quit \033[0m\r\n\n'
