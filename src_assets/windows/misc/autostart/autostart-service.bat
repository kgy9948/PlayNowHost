@echo off

rem Start PlayNow Host at boot and restart it on failure
sc config PlayNowHostService start= auto
sc failure PlayNowHostService reset= 86400 actions= restart/3000/restart/5000/restart/10000
sc failureflag PlayNowHostService 1
