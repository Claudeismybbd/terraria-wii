; The Windows installer. It holds TerraView's code, the converters and a small Wii compiler, but
; nothing from Terraria: the game is converted from the player's own copy while installing.
; Built by make_installer.sh, which puts everything in the "payload" folder first.
;
; NSIS only does the packing here: it starts the real window (gui.exe, from gui.c) right away and
; unpacks the rest behind it. Without a window: TerrariaWiiSetup.exe /S, with the folders in the
; environment variables TERRARIA_DIR, TERRARIA_WII_DEST and (optional) TERRARIA_OGC_DIR.
Unicode true
!include LogicLib.nsh
!include FileFunc.nsh
!include x64.nsh

Name "Terraria Wii"
OutFile "${OUT}"
Icon "setup.ico"
RequestExecutionLevel user
SilentInstall silent
SetCompressor /SOLID lzma
SetCompressorDictSize 64
VIProductVersion "${VERSION}.0.0"
VIAddVersionKey ProductName "Terraria Wii"
VIAddVersionKey FileDescription "Terraria Wii Setup"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "Fan project. Terraria is made by Re-Logic."

Var Game
Var Dest
Var Ogc
Var Window

Function .onInit
	${IfNot} ${RunningX64}
		MessageBox MB_ICONSTOP "This installer needs 64-bit Windows."
		Abort
	${EndIf}
FunctionEnd

; a path like E:\ would end in \" on the command line, which Windows reads as a quote
!macro TRIM var
	StrCpy $1 ${var} 1 -1
	${If} $1 == "\"
		StrCpy ${var} ${var} -1
	${EndIf}
!macroend

Section
	InitPluginsDir
	SetOutPath "$PLUGINSDIR\w"
	${GetParameters} $0
	${GetOptions} $0 "/S" $1
	${If} ${Errors}
		ClearErrors
		File "gui.exe"                              ; (first in the archive, so it's there at once)
		System::Call 'kernel32::SetEnvironmentVariable(t "TERRARIA_WII_FROM", t "$EXEDIR")'
		System::Call '*(&l4, p 0, p 0, p 0, i, i, i, i, i, i, i, i, &i2, &i2, p, p, p, p) p .r2'
		System::Call '*(p, p, i, i) p .r3'
		System::Call 'kernel32::CreateProcess(p 0, t `"$PLUGINSDIR\w\gui.exe" "$PLUGINSDIR\w" "${VERSION}"`, p 0, p 0, i 0, i 0, p 0, t "$PLUGINSDIR\w", p r2, p r3) i .r4'
		System::Call '*$3(p .s, p .r5, i, i)'
		Pop $Window
		System::Free $2
		System::Free $3
		${If} $4 == 0
			MessageBox MB_ICONSTOP "The installer's window couldn't start. An antivirus program may be blocking it."
			Abort
		${EndIf}
		System::Call 'kernel32::CloseHandle(p r5)'
		File /r "payload\*"
		${If} ${Errors}
			FileOpen $0 "$PLUGINSDIR\w\failed" w
		${Else}
			FileOpen $0 "$PLUGINSDIR\w\ready" w
		${EndIf}
		FileClose $0
		System::Call 'kernel32::WaitForSingleObject(p $Window, i -1)'
		System::Call 'kernel32::GetExitCodeProcess(p $Window, *i .r0)'
		SetErrorLevel $0
	${Else}
		ReadEnvStr $Game TERRARIA_DIR
		ReadEnvStr $Dest TERRARIA_WII_DEST
		ReadEnvStr $Ogc TERRARIA_OGC_DIR
		${If} $Game == ""
		${OrIf} $Dest == ""
			SetErrorLevel 2
			Abort
		${EndIf}
		!insertmacro TRIM $Game
		!insertmacro TRIM $Dest
		!insertmacro TRIM $Ogc
		File /r "payload\*"
		System::Call 'kernel32::SetEnvironmentVariable(t "PATH", t "$PLUGINSDIR\w\bin")'
		StrCpy $0 '--terraria "$Game" --install "$Dest" --toolchain "$PLUGINSDIR\w\toolchain" --strict'
		${If} $Ogc != ""
			StrCpy $0 '$0 --console "$Ogc"'
		${EndIf}
		nsExec::Exec '"$PLUGINSDIR\w\python\python.exe" -I -X utf8 -u "$PLUGINSDIR\w\project\setup.py" $0'
		Pop $1
		${If} $1 != 0
			SetErrorLevel 1
		${EndIf}
	${EndIf}
	SetOutPath "$TEMP"
SectionEnd
