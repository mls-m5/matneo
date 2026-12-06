#!/usr/bin/env python3
"""Decode IrDA SIR frames from a matneo IR byte log.

Usage: irda_decode.py [LOG]   (reads stdin without LOG)

Input lines, as printed by matneo-check:
  ir A>B C0        (--ir-peer --ir-log; " lost" at the end when not received)
  ir: C0           (single machine: everything the Neo sent)

For each direction separately, the SIR framing is undone (IrPHY 1.4, 9600-115200
baud): extra BOFs (FF before C0), BOF C0, EOF C1, control escape 7D with XOR 20.
The 16-bit FCS (CRC-16-CCITT, reflected, init FFFF, ones complement, sent low
byte first) is checked, then the IrLAP frame (IrLAP 1.1) is described: address
(connection address + C/R bit), control (I, S or U frame), XID discovery
fields, SNRM/UA negotiation parameters and IrLMP headers of I frames.
Python standard library only.
"""
import re
import sys

BOF, EOF, CE = 0xC0, 0xC1, 0x7D

U_FRAMES = {  # control & ~0x10 (P/F bit)
    0x2F: 'XID',   # command 0x2F / response 0xAF
    0xAF: 'XID',
    0x83: 'SNRM',  # response with the same code: RNRM
    0x63: 'UA',
    0x43: 'DISC',  # response: RD
    0x0F: 'DM',
    0x03: 'UI',
    0x87: 'FRMR',
    0xE3: 'TEST',
}
S_FRAMES = {0: 'RR', 1: 'RNR', 2: 'REJ', 3: 'SREJ'}
NEGOTIATION = {
    0x01: 'baud rate', 0x82: 'max turnaround', 0x83: 'data size', 0x84: 'window size',
    0x85: 'additional BOFs', 0x86: 'min turnaround', 0x08: 'link disconnect',
}
BAUD_BITS = ['2400', '9600', '19200', '38400', '57600', '115200', '576000', '1152000']
LMP_OPCODES = {0x01: 'connect', 0x81: 'connect confirm', 0x02: 'disconnect', 0x03: 'access mode'}
OBEX_OPCODES = {0x80: 'CONNECT', 0x81: 'DISCONNECT', 0x02: 'PUT', 0x82: 'PUT final', 0x03: 'GET', 0x83: 'GET final',
                0x85: 'SETPATH', 0xFF: 'ABORT', 0x10: 'Continue', 0x90: 'Continue', 0xA0: 'Success', 0xC0: 'Bad Request',
                0xC3: 'Forbidden', 0xC4: 'Not Found', 0xD3: 'Service Unavailable'}
OBEX_HEADERS = {0x01: 'Name', 0x42: 'Type', 0x44: 'Time', 0x46: 'Target', 0x48: 'Body', 0x49: 'End of Body',
                0x4A: 'Who', 0xC0: 'Count', 0xC3: 'Length', 0xCB: 'Connection Id', 0x05: 'Description'}


def fcs16(data):
    """CRC-16-CCITT as IrDA/PPP use it: returns the residual over data + FCS."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc


def frames(byte_stream):
    """Yields (frame bytes without FCS, fcs_ok, extra_bofs) for one direction."""
    inside, escaped, data, bofs = False, False, [], 0
    for value in byte_stream:
        if value == BOF:
            inside, escaped, data = True, False, []
            continue
        if not inside:
            if value == 0xFF:
                bofs += 1
            continue
        if value == EOF:
            inside = False
            if len(data) >= 3:
                yield data[:-2], fcs16(data) == 0xF0B8, bofs
            bofs = 0
            continue
        if value == CE:
            escaped = True
            continue
        if escaped:
            value ^= 0x20
            escaped = False
        data.append(value)


def ascii_of(data):
    return ''.join(chr(b) if 32 <= b < 127 else '.' for b in data)


def le32(data, offset):
    return int.from_bytes(bytes(data[offset:offset + 4]), 'little')


def describe_parameters(data):
    parts, i = [], 0
    while i + 2 <= len(data):
        pi, pl = data[i], data[i + 1]
        pv = data[i + 2:i + 2 + pl]
        name = NEGOTIATION.get(pi, f'PI {pi:02X}')
        value = int.from_bytes(bytes(pv), 'little')
        if pi == 0x01:
            rates = [rate for bit, rate in enumerate(BAUD_BITS) if value & (1 << bit)]
            parts.append(f'{name} {"/".join(rates)}')
        else:
            parts.append(f'{name} {value:#x}')
        i += 2 + pl
    return ', '.join(parts)


def describe_obex(data, response):
    if not data:
        return ''
    opcode = data[0]
    name = OBEX_OPCODES.get(opcode, f'{opcode:#04x}')
    text = f'OBEX {name}'
    i = 3
    if opcode == 0x80 or (response and len(data) >= 7 and data[3] == 0x10):
        if len(data) >= 7:
            text += f' version {data[3] >> 4}.{data[3] & 15} max packet {int.from_bytes(bytes(data[5:7]), "big")}'
        i = 7
    while i < len(data):
        hi = data[i]
        kind = hi >> 6
        name = OBEX_HEADERS.get(hi, f'HI {hi:02X}')
        if kind in (0, 1):
            if i + 3 > len(data):
                break
            length = int.from_bytes(bytes(data[i + 1:i + 3]), 'big')
            value = bytes(data[i + 3:i + length])
            if kind == 0:
                shown = value.decode('utf-16-be', 'replace').rstrip('\x00')
            else:
                shown = ascii_of(value)
            text += f', {name} "{shown}"'
            i += max(length, 3)
        elif kind == 2:
            text += f', {name} {data[i + 1] if i + 1 < len(data) else 0}'
            i += 2
        else:
            text += f', {name} {int.from_bytes(bytes(data[i + 1:i + 5]), "big")}'
            i += 5
    return text


def describe_tinytp(payload):
    header = payload[0]
    text = f'TTP credit {header & 0x7F}{" more" if header & 0x80 else ""}'
    data = payload[1:]
    if data:
        text += ' | ' + describe_obex(data, data[0] & 0x80 and data[0] not in (0x80, 0x81, 0x82, 0x83, 0x85))
    return text


def describe(frame):
    address, control = frame[0], frame[1]
    info = frame[2:]
    command = bool(address & 1)
    connection = address >> 1
    text = f'addr {connection:02X} {"cmd" if command else "rsp"} '
    pf = ' P/F' if control & 0x10 else ''
    if control & 1 == 0:  # I frame
        text += f'I Ns={(control >> 1) & 7} Nr={control >> 5}{pf}'
        if len(info) >= 2:
            dlsap, slsap = info[0], info[1]
            if dlsap & 0x80:
                opcode = info[2] if len(info) > 2 else 0
                text += f' | LMP control {LMP_OPCODES.get(opcode, hex(opcode))} {slsap & 0x7F}->{dlsap & 0x7F}'
                payload = info[3:]
            else:
                text += f' | LMP data {slsap & 0x7F}->{dlsap & 0x7F}'
                payload = info[2:]
                if (dlsap & 0x7F) != 0 and payload:  # LSAP 0 is IAS; others here carry TinyTP
                    return text + ' | ' + describe_tinytp(payload)
            if payload:
                text += f' [{len(payload)}] {bytes(payload).hex(" ")} "{ascii_of(payload)}"'
        return text
    if control & 3 == 1:  # S frame
        return text + f'{S_FRAMES[(control >> 2) & 3]} Nr={control >> 5}{pf}'
    code = control & ~0x10
    name = U_FRAMES.get(code, f'U {control:02X}')
    if code == 0x83 and not command:
        name = 'RNRM'
    if code == 0x43 and not command:
        name = 'RD'
    text += name + pf
    if name == 'XID' and len(info) >= 11:
        slots = {0: 1, 1: 6, 2: 8, 3: 16}[info[9] & 3]
        text += (f' source {le32(info, 1):08X} dest {le32(info, 5):08X} slots {slots}'
                 f' slot {info[10]}')
        if len(info) > 12:
            discovery = info[12:]
            text += f' info {bytes(discovery).hex(" ")} "{ascii_of(discovery)}"'
    elif name == 'SNRM' and len(info) >= 8:
        text += f' source {le32(info, 0):08X} dest {le32(info, 4):08X} new addr {info[8] >> 1 if len(info) > 8 else 0:02X}'
        if len(info) > 9:
            text += ' | ' + describe_parameters(info[9:])
    elif name == 'UA' and len(info) >= 8:
        text += f' source {le32(info, 0):08X} dest {le32(info, 4):08X}'
        if len(info) > 8:
            text += ' | ' + describe_parameters(info[8:])
    elif info:
        text += f' [{len(info)}] {bytes(info).hex(" ")}'
    return text


def main():
    source = open(sys.argv[1]) if len(sys.argv) > 1 else sys.stdin
    streams = {}
    order = []  # (direction, index) in the order frames end, for a readable interleaving
    pattern = re.compile(r'^ir(?: (A>B|B>A)|:) ([0-9A-Fa-f]{2})( lost)?')
    events = []
    for line in source:
        match = pattern.match(line)
        if match:
            events.append((match.group(1) or 'out', int(match.group(2), 16), bool(match.group(3))))
    # Frame per direction, keeping the global order of each frame's EOF.
    parsers = {}
    for direction, value, lost in events:
        if direction not in parsers:
            streams[direction] = []
            parsers[direction] = None
        streams[direction].append(value)
        if value == EOF:
            order.append(direction)
    decoded = {direction: list(frames(stream)) for direction, stream in streams.items()}
    position = {direction: 0 for direction in decoded}
    lost_total = sum(1 for _, _, lost in events if lost)
    for direction in order:
        index = position[direction]
        if index >= len(decoded[direction]):
            continue
        frame, ok, bofs = decoded[direction][index]
        position[direction] += 1
        flag = '' if ok else '  FCS ERROR'
        print(f'{direction} {describe(frame)}{flag}')
    if lost_total:
        print(f'({lost_total} bytes were lost on the link)')


if __name__ == '__main__':
    main()
