# SPDX-License-Identifier: GPL-3.0-or-later
# shot.ps1 -Out <png> -ProcId <pid>: one frame of the game's window through ffmpeg's gfxcapture
# (the window may be off the monitor). The Vulkan renderer has no frame capture of its own.
param([string]$Out, [int]$ProcId=0)
$h=(Get-Process -Id $ProcId).MainWindowHandle.ToInt64()
if(Test-Path $Out){ Remove-Item $Out }
$p = Start-Process -FilePath ffmpeg -ArgumentList @("-hide_banner","-loglevel","error","-y","-filter_complex","gfxcapture=hwnd=${h}:capture_cursor=0,hwdownload,format=bgra","-frames:v","1",$Out) -NoNewWindow -PassThru
for($i=0;$i -lt 150;$i++){ if($p.HasExited){break}; if((Test-Path $Out) -and (Get-Item $Out).Length -gt 0 -and $i -gt 20){ break }; Start-Sleep -Milliseconds 100 }
if(-not $p.HasExited){ Start-Sleep -Milliseconds 500; try{ $p.Kill() }catch{} }
$Out
