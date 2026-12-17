@echo off

rem PlayNow Host: remove firewall rules (also the legacy Apollo name used by older builds)
netsh advfirewall firewall delete rule name="PlayNow Host"
