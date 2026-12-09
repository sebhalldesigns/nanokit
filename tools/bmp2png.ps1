# usage: powershell -File tools/bmp2png.ps1 in.bmp out.png   (so screenshots can be viewed)
param($In, $Out)
Add-Type -AssemblyName System.Drawing
$i = [System.Drawing.Image]::FromFile((Resolve-Path $In).Path); $i.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $i.Dispose()
