@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul
cl /nologo /O2 probe.cpp /link /BASE:0x10000000 /FIXED /LARGEADDRESSAWARE /ENTRY:EarlyEntry /SUBSYSTEM:CONSOLE
