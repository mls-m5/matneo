/* OS service stubs, see sdk/include/neo/syscalls.h. Each service has its own
 * section so --gc-sections drops the unused ones. */
.macro neo_syscall number, name
    .section .text.\name,"ax"
    .balign 2
    .globl \name
    .type \name,@function
\name:
    .word 0xA000 + 4 * \number
    .size \name, 2
.endm

    neo_syscall 0, ClearScreen
    neo_syscall 1, SetCursor
    neo_syscall 2, GetCursorPos
    neo_syscall 3, PutStringCentered
    neo_syscall 4, PutChar
    neo_syscall 5, PutStringRaw
    neo_syscall 6, SetCursorMode
    neo_syscall 8, ClearRowCols
    neo_syscall 9, ClearRows
    neo_syscall 10, SaveScreen
    neo_syscall 11, RestoreScreen
    neo_syscall 12, PutString
    neo_syscall 18, DrawBitmap
    neo_syscall 19, RasterOp
    neo_syscall 34, _neo_WaitForKey
    neo_syscall 37, _neo_GetKey
    neo_syscall 38, DrainKeyBuffer
    neo_syscall 39, _neo_IsKeyReady
    neo_syscall 41, ScanKeyboard
    neo_syscall 44, _neo_IsKeyDownNow
    neo_syscall 45, _neo_IsMatrixKeyDown
    neo_syscall 51, _neo_GetKeyReleaseEvents
    neo_syscall 52, SetKeyReleaseEvents
    neo_syscall 53, SleepCentiseconds
    neo_syscall 55, GetUptimeSeconds
    neo_syscall 56, GetUptimeCentiseconds
    neo_syscall 57, GetUptimeMilliseconds
    neo_syscall 72, RefreshBatteryMeasurements
    neo_syscall 74, GetBatteryDischargePercent
    neo_syscall 75, GetBatteryMillivolts
    neo_syscall 93, _neo_IsIdleSleepEnabled
    neo_syscall 94, SetIdleSleepEnabled
    neo_syscall 95, _neo_IsAutoPowerOffEnabled
    neo_syscall 96, SetAutoPowerOffEnabled
    neo_syscall 97, _neo_GetAutoPowerOffMinutes
    neo_syscall 100, FileSeek
    neo_syscall 101, FileTell
    neo_syscall 102, FileWriteBuffer
    neo_syscall 103, FileReadBuffer
    neo_syscall 106, FileGetCurrentId
    neo_syscall 107, FileGetFreeSpace
    neo_syscall 109, FileQuerySize
    neo_syscall 110, FileSetCurrentLength
    neo_syscall 111, FileGetCapacity
    neo_syscall 114, FileOpen
    neo_syscall 115, FileClose
    neo_syscall 122, FileCreate
    neo_syscall 123, FileDelete
    neo_syscall 124, _neo_FileAccessName
    neo_syscall 125, FileAccessTag
    neo_syscall 126, FileFindByTag
    neo_syscall 127, FileResolveId
    neo_syscall 131, ClipboardSet
    neo_syscall 132, ClipboardGet
    neo_syscall 135, ClipboardGetLength
    neo_syscall 143, AppletFindById
    neo_syscall 144, _neo_AppletGetName
    neo_syscall 145, _neo_AppletSendMessage

/* uint32_t _neo_AppletGetNameEnd(uint32_t index, char *name): AppletGetName,
 * returning the OS's A0 instead of the flag: on success it points just past
 * the copied name inside the applet's header (betawise os3k_applet.c reads
 * the header the same way). 0 on failure. */
    .section .text._neo_AppletGetNameEnd,"ax"
    .balign 2
    .globl _neo_AppletGetNameEnd
    .type _neo_AppletGetNameEnd,@function
_neo_AppletGetNameEnd:
    move.l 8(%sp),-(%sp)
    move.l 8(%sp),-(%sp)
    jsr _neo_AppletGetName(%pc)
    addq.l #8,%sp
    tst.b %d0
    beq.s 1f
    move.l %a0,%d0
    rts
1:  moveq #0,%d0
    rts
    .size _neo_AppletGetNameEnd, .-_neo_AppletGetNameEnd

    .section .note.GNU-stack,"",@progbits
