; The Windows installer. It holds TerraView's code, the converters and a small Wii compiler, but
; nothing from Terraria: the game is converted from the player's own copy while installing.
; Built by make_installer.sh, which puts everything in the "payload" folder first.
Unicode true
!include MUI2.nsh
!include nsDialogs.nsh
!include LogicLib.nsh
!include WinMessages.nsh
!include x64.nsh

Name "Terraria Wii"
OutFile "${OUT}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 64
ShowInstDetails show
BrandingText "Terraria Wii ${VERSION} - fan project, not affiliated with Re-Logic"
VIProductVersion "${VERSION}.0.0"
VIAddVersionKey ProductName "Terraria Wii"
VIAddVersionKey FileDescription "Terraria Wii installer"
VIAddVersionKey FileVersion "${VERSION}"
VIAddVersionKey LegalCopyright "Fan project. Terraria is made by Re-Logic."

Var GameDir
Var DestDir
Var OgcDir
Var WantMusic
Var hGame
Var hDest
Var hConsole
Var hMusic

!define MUI_ABORTWARNING
!define MUI_ABORTWARNING_TEXT "Stop installing Terraria Wii?"
!define MUI_WELCOMEPAGE_TITLE "Terraria Wii"
!define MUI_WELCOMEPAGE_TEXT "This puts Terraria 1.0.6.1 on your Wii's SD card, or in Dolphin.$\r$\n$\r$\nYou need your own copy of Terraria 1.0.6.1 for PC (Terraria.exe with its Content folder). Other versions won't work.$\r$\n$\r$\nNothing else is needed. The game is converted from your copy on this computer, which takes a few minutes.$\r$\n$\r$\nThe finished files contain parts of Terraria, so please don't upload or share them."
!insertmacro MUI_PAGE_WELCOME
Page custom FoldersShow FoldersLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TEXT_LARGE
!define MUI_FINISHPAGE_TITLE "Terraria Wii is ready"
!define MUI_FINISHPAGE_TEXT "On a Wii: put the SD card in and start Terraria Wii from the Homebrew Channel.$\r$\n$\r$\nIn Dolphin: open boot.dol from the game's folder.$\r$\n$\r$\nPC worlds go in the worlds folder, characters in players."
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Open the game's folder"
!define MUI_FINISHPAGE_RUN_FUNCTION OpenFolder
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_LANGUAGE "English"

Function OpenFolder
	ExecShell "open" "$DestDir\apps\TerraView"
FunctionEnd

Function .onInit
	${IfNot} ${RunningX64}
		MessageBox MB_ICONSTOP "This installer needs 64-bit Windows."
		Abort
	${EndIf}
	StrCpy $WantMusic ${BST_CHECKED}
	; Dolphin's SD card folder, if there is one
	${If} ${FileExists} "$DOCUMENTS\Dolphin Emulator\Load\WiiSDSync\*.*"
		StrCpy $DestDir "$DOCUMENTS\Dolphin Emulator\Load\WiiSDSync"
	${ElseIf} ${FileExists} "$APPDATA\Dolphin Emulator\Load\WiiSDSync\*.*"
		StrCpy $DestDir "$APPDATA\Dolphin Emulator\Load\WiiSDSync"
	${EndIf}
	${If} ${FileExists} "$EXEDIR\Terraria.exe"
		StrCpy $GameDir "$EXEDIR"
	${EndIf}
FunctionEnd

!macro FOLDER_ROW y label var handle func
	${NSD_CreateLabel} 0 ${y}u 100% 9u "${label}"
	Pop $0
	!define /math ROW_Y ${y} + 10
	${NSD_CreateDirRequest} 0 ${ROW_Y}u 78% 13u "${var}"
	Pop ${handle}
	${NSD_CreateBrowseButton} 80% ${ROW_Y}u 20% 13u "Browse..."
	Pop $0
	${NSD_OnClick} $0 ${func}
	!undef ROW_Y
!macroend

Function FoldersShow
	!insertmacro MUI_HEADER_TEXT "Choose folders" "Where your Terraria is, and where the Wii version should go."
	nsDialogs::Create 1018
	Pop $0
	!insertmacro FOLDER_ROW 0 "Your Terraria 1.0.6.1 folder (the one with Terraria.exe in it):" $GameDir $hGame BrowseGame
	!insertmacro FOLDER_ROW 32 "Install to: your SD card, or Dolphin's SD card folder" $DestDir $hDest BrowseDest
	!insertmacro FOLDER_ROW 64 "Optional: TerrariaOGC folder, for the Xbox 360 style menus (leave empty to skip)" $OgcDir $hConsole BrowseConsole
	${NSD_CreateCheckbox} 0 98u 100% 11u "Convert the music too"
	Pop $hMusic
	${NSD_SetState} $hMusic $WantMusic
	${NSD_CreateLabel} 0 114u 100% 20u "Your worlds, characters and settings are kept if the game is already there."
	Pop $0
	nsDialogs::Show
FunctionEnd

!macro BROWSE name var handle title
Function ${name}
	${NSD_GetText} ${handle} $0
	nsDialogs::SelectFolderDialog "${title}" "$0"
	Pop $0
	${If} $0 != error
		${NSD_SetText} ${handle} "$0"
	${EndIf}
FunctionEnd
!macroend
!insertmacro BROWSE BrowseGame $GameDir $hGame "Your Terraria 1.0.6.1 folder"
!insertmacro BROWSE BrowseDest $DestDir $hDest "Your SD card, or Dolphin's SD card folder"
!insertmacro BROWSE BrowseConsole $OgcDir $hConsole "The TerrariaOGC folder"

; a path like E:\ would end in \" on the command line, which Windows reads as a quote
!macro TRIM var
	StrCpy $1 ${var} 1 -1
	${If} $1 == "\"
		StrCpy ${var} ${var} -1
	${EndIf}
!macroend

Function CheckAll
	!insertmacro TRIM $GameDir
	!insertmacro TRIM $DestDir
	!insertmacro TRIM $OgcDir
	StrCpy $R0 ""
	${IfNot} ${FileExists} "$GameDir\Terraria.exe"
		StrCpy $R0 "There's no Terraria.exe in that Terraria folder."
	${ElseIfNot} ${FileExists} "$GameDir\Content\Images\*.*"
		StrCpy $R0 "There's no Content folder next to Terraria.exe. The whole Terraria folder is needed."
	${ElseIf} $DestDir == ""
		StrCpy $R0 "Choose where to install: your SD card, or Dolphin's SD card folder."
	${ElseIfNot} ${FileExists} "$DestDir\*.*"
		StrCpy $R0 "The folder to install to doesn't exist. Is the SD card in?"
	${ElseIf} $OgcDir != ""
	${AndIfNot} ${FileExists} "$OgcDir\*.*"
		StrCpy $R0 "That TerrariaOGC folder doesn't exist. Leave it empty to skip it."
	${EndIf}
FunctionEnd

Function FoldersLeave
	${NSD_GetText} $hGame $GameDir
	${NSD_GetText} $hDest $DestDir
	${NSD_GetText} $hConsole $OgcDir
	${NSD_GetState} $hMusic $WantMusic
	Call CheckAll
	${If} $R0 != ""
		MessageBox MB_ICONEXCLAMATION "$R0"
		Abort
	${EndIf}
FunctionEnd

Section
	; silent use: TerrariaWiiSetup.exe /S, with the folders in these environment variables
	${If} ${Silent}
		ReadEnvStr $GameDir TERRARIA_DIR
		ReadEnvStr $DestDir TERRARIA_WII_DEST
		ReadEnvStr $OgcDir TERRARIA_OGC_DIR
		Call CheckAll
		${If} $R0 != ""
			SetErrorLevel 2
			Abort "$R0"
		${EndIf}
	${EndIf}
	InitPluginsDir
	SetOutPath "$PLUGINSDIR\w"
	SetDetailsPrint textonly
	DetailPrint "Unpacking the converter..."
	File /r "payload\*"
	SetDetailsPrint both
	System::Call 'kernel32::GetEnvironmentVariable(t "PATH", t .r2, i ${NSIS_MAX_STRLEN})'
	System::Call 'kernel32::SetEnvironmentVariable(t "PATH", t "$PLUGINSDIR\w\bin")'
	StrCpy $0 '--terraria "$GameDir" --install "$DestDir" --toolchain "$PLUGINSDIR\w\toolchain" --strict'
	${If} $OgcDir != ""
		StrCpy $0 '$0 --console "$OgcDir"'
	${EndIf}
	${If} $WantMusic != ${BST_CHECKED}
		StrCpy $0 '$0 --no-music'
	${EndIf}
	nsExec::ExecToLog '"$PLUGINSDIR\w\python\python.exe" -I -X utf8 -u "$PLUGINSDIR\w\project\setup.py" $0'
	Pop $1
	SetOutPath "$TEMP"
	${If} $1 != 0
		SetErrorLevel 1
		DetailPrint ""
		DetailPrint "Terraria Wii was not installed. The reason is just above."
		${IfNot} ${Silent}
			ClearErrors
			StrCpy $2 "The reason is at the bottom of the list."
			FileOpen $3 "$PLUGINSDIR\w\project\error.txt" r
			${IfNot} ${Errors}
				FileReadUTF16LE $3 $2
				FileClose $3
			${EndIf}
			MessageBox MB_ICONSTOP "Terraria Wii couldn't be installed.$\r$\n$\r$\n$2"
		${EndIf}
		Abort
	${EndIf}
SectionEnd
