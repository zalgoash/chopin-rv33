#!/usr/bin/env python3
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

modeEnv = os.environ.get("RV33_MODE", "auto")
isLocal = (modeEnv == "local") or (
    modeEnv == "auto"
    and os.path.exists("/sys/kernel/rv33/status")
    and os.path.exists("/dev/rv33_tcm")
)
adbBin = os.environ.get("ADB") or shutil.which("adb") or "adb"

def readSysfs(pathStr):
    with open(pathStr, "r", encoding="utf-8") as f:
        return f.read()

def writeSysfs(pathStr, textVal):
    with open(pathStr, "w", encoding="utf-8") as f:
        f.write(textVal)

def runShell(cmdStr):
    return subprocess.check_output([adbBin, "shell", cmdStr], text=True)

def sendCmd(cmdStr):
    if isLocal:
        writeSysfs("/sys/kernel/rv33/cmd", cmdStr)
    else:
        runShell(f"echo {cmdStr} > /sys/kernel/rv33/cmd")

def readRaw(offVal, byteLen):
    assert offVal % 4 == 0 and byteLen % 4 == 0
    if byteLen == 0:
        return b""
    if isLocal:
        fd = os.open("/dev/rv33_tcm", os.O_RDONLY)
        try:
            chunks = []
            remLen = byteLen
            curOff = offVal
            while remLen > 0:
                stepLen = 4096 if remLen > 4096 else remLen
                blockData = os.pread(fd, stepLen, curOff)
                if not blockData:
                    raise EOFError("rv33_tcm eof")
                chunks.append(blockData)
                curOff += len(blockData)
                remLen -= len(blockData)
            return b"".join(chunks)
        finally:
            os.close(fd)
    return subprocess.check_output(
        [adbBin, "exec-out", f"dd if=/dev/rv33_tcm bs=4 skip={offVal // 4} count={byteLen // 4} 2>/dev/null"]
    )

def readWord(offVal):
    return struct.unpack("<I", readRaw(offVal, 4))[0]

def writeBytes(offVal, rawBytes):
    assert offVal % 4 == 0
    if len(rawBytes) % 4:
        rawBytes += b"\x00" * (4 - len(rawBytes) % 4)
    if isLocal:
        fd = os.open("/dev/rv33_tcm", os.O_WRONLY)
        try:
            posVal = 0
            totalLen = len(rawBytes)
            while posVal < totalLen:
                chunkData = rawBytes[posVal:posVal + 4096]
                writtenLen = os.pwrite(fd, chunkData, offVal + posVal)
                if writtenLen <= 0:
                    raise IOError("rv33_tcm write fail")
                posVal += writtenLen
        finally:
            os.close(fd)
        return
    fd, tmpLocal = tempfile.mkstemp(prefix="rv33_")
    try:
        os.write(fd, rawBytes)
        os.close(fd)
        tmpRemote = "/data/local/tmp/_rv33_xfer.bin"
        subprocess.check_call([adbBin, "push", tmpLocal, tmpRemote], stdout=subprocess.DEVNULL)
        runShell(f"dd if={tmpRemote} of=/dev/rv33_tcm bs=4 seek={offVal // 4} conv=notrunc 2>/dev/null && rm -f {tmpRemote}")
    finally:
        if os.path.exists(tmpLocal):
            os.unlink(tmpLocal)

def showStatus():
    if isLocal:
        print(readSysfs("/sys/kernel/rv33/status").strip())
    else:
        print(runShell("cat /sys/kernel/rv33/status").strip())

def showInfo():
    rawBuf = readRaw(0x100, 76)
    (magicVal, h0Cnt, h1Cnt, misaVal, mvendorId, marchId, mimpId,
     cmdCode, seqNum, argVal, bufLen, statusCode, resWord0, resWord1,
     readyFlag, _, mcauseVal, mepcVal, mtvalVal) = struct.unpack("<19I", rawBuf)
    isaExts = "".join(ch for bitIdx, ch in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZ") if misaVal & (1 << bitIdx))
    print(f"magic={magicVal:#010x} ready={readyFlag} misa={misaVal:#010x} (RV32{isaExts})")
    print(f"mvendorid={mvendorId:#x} marchid={marchId:#x} mimpid={mimpId:#x}")
    print(f"hart0Cnt={h0Cnt} hart1Cnt={h1Cnt}")
    print(f"seq={seqNum} cmd={cmdCode} res0={resWord0:#010x} res1={resWord1:#010x}")
    if mcauseVal != 0 or mepcVal != 0:
        print(f"trap mcause={mcauseVal:#010x} mepc={mepcVal:#010x} mtval={mtvalVal:#010x}")

def callRpc(opCode, argVal=0, payloadBytes=b""):
    if payloadBytes:
        writeBytes(0x200, payloadBytes)
    writeBytes(0x124, struct.pack("<II", argVal, len(payloadBytes)))
    writeBytes(0x11c, struct.pack("<I", opCode))
    for _ in range(100):
        if readWord(0x11c) == 0:
            return readWord(0x130), readWord(0x134), readWord(0x120)
        time.sleep(0.01)
    raise TimeoutError("rv33 rpc timeout")

def dumpHex(offVal, byteLen):
    rawBuf = readRaw(offVal, byteLen)
    for idx in range(0, len(rawBuf), 16):
        sliceBuf = rawBuf[idx:idx + 16]
        hexStr = " ".join(f"{b:02x}" for b in sliceBuf)
        ascStr = "".join(chr(b) if 32 <= b < 127 else "." for b in sliceBuf)
        print(f"{offVal + idx:06x}: {hexStr:<47}  {ascStr}")

def doRestore():
    sendCmd("halt")
    if isLocal:
        writeSysfs("/sys/class/misc/scp/scp_reset", "666 1 1\n")
    else:
        runShell('echo "666 1 1" > /sys/class/misc/scp/scp_reset')
    time.sleep(3.5)
    if isLocal:
        print(readSysfs("/sys/class/misc/scp/scp_A_status").strip())
    else:
        print(runShell("cat /sys/class/misc/scp/scp_A_status").strip())

def mainEntry():
    argList = sys.argv[1:]
    if not argList:
        print("usage: rv33.py {status|info|demo|halt|start|restore|run <bin> [--smp]|ping <hex>|crc32 <str>|fpu <iters>|read <off> <len>|write <off> <hex>}")
        sys.exit(1)
    opName = argList[0]
    if opName == "status":
        showStatus()
    elif opName == "info":
        showInfo()
    elif opName in ("demo", "halt", "start"):
        sendCmd(opName)
        time.sleep(0.05)
        showStatus()
    elif opName == "restore":
        doRestore()
    elif opName == "run":
        smpMode = "--smp" in argList
        binPath = [a for a in argList[1:] if not a.startswith("--")][0]
        sendCmd("halt")
        with open(binPath, "rb") as f:
            writeBytes(0, f.read())
        sendCmd("startBoth" if smpMode else "start")
        time.sleep(0.05)
        showStatus()
        showInfo()
    elif opName == "ping":
        inVal = int(argList[1], 0)
        res0, res1, seqNum = callRpc(1, argVal=inVal)
        print(f"seq={seqNum} echo={res0:#010x} expected={(inVal ^ 0xa5a55a5a):#010x} hart0Cnt={res1}")
    elif opName == "crc32":
        dataBytes = " ".join(argList[1:]).encode()
        res0, res1, seqNum = callRpc(2, payloadBytes=dataBytes)
        pyCrc = zlib.crc32(dataBytes) & 0xffffffff
        print(f"seq={seqNum} len={res1} rv33={res0:#010x} python={pyCrc:#010x} match={res0 == pyCrc}")
    elif opName == "fpu":
        iterCount = int(argList[1], 0) if len(argList) > 1 else 1000
        res0, res1, seqNum = callRpc(3, argVal=iterCount)
        fpuVal = struct.unpack("<f", struct.pack("<I", res0))[0]
        print(f"seq={seqNum} iters={res1} bits={res0:#010x} float={fpuVal:.6f}")
    elif opName == "read":
        dumpHex(int(argList[1], 0), int(argList[2], 0))
    elif opName == "write":
        writeBytes(int(argList[1], 0), bytes.fromhex(argList[2]))
    else:
        raise SystemExit(f"bad op: {opName}")

if __name__ == "__main__":
    mainEntry()