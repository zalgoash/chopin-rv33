#include <stdint.h>

#define RV33_MAGIC 0x52563333U

struct rv33Mbox {
	volatile uint32_t magicVal;
	volatile uint32_t hart0Cnt;
	volatile uint32_t hart1Cnt;
	volatile uint32_t misaVal;
	volatile uint32_t mvendorId;
	volatile uint32_t marchId;
	volatile uint32_t mimpId;
	volatile uint32_t cmdCode;
	volatile uint32_t seqNum;
	volatile uint32_t argVal;
	volatile uint32_t bufLen;
	volatile uint32_t statusCode;
	volatile uint32_t resWord0;
	volatile uint32_t resWord1;
	volatile uint32_t readyFlag;
	volatile uint32_t rsvWord;
	volatile uint32_t mcauseVal;
	volatile uint32_t mepcVal;
	volatile uint32_t mtvalVal;
};

__attribute__((section(".mbox")))
static struct rv33Mbox mboxState;

__attribute__((section(".rpcbuf")))
static volatile uint8_t rpcBuffer[3584];

static inline uint32_t readMisa(void)
{
	uint32_t outVal;
	__asm__ volatile("csrr %0, misa" : "=r"(outVal));
	return outVal;
}

static inline uint32_t readMvendorId(void)
{
	uint32_t outVal;
	__asm__ volatile("csrr %0, mvendorid" : "=r"(outVal));
	return outVal;
}

static inline uint32_t readMarchId(void)
{
	uint32_t outVal;
	__asm__ volatile("csrr %0, marchid" : "=r"(outVal));
	return outVal;
}

static inline uint32_t readMimpId(void)
{
	uint32_t outVal;
	__asm__ volatile("csrr %0, mimpid" : "=r"(outVal));
	return outVal;
}

static uint32_t calcCrc32(const volatile uint8_t *dataPtr, uint32_t dataLen)
{
	uint32_t crcVal = 0xffffffffU;
	uint32_t idx, bitIdx;
	for (idx = 0; idx < dataLen; idx++) {
		crcVal ^= dataPtr[idx];
		for (bitIdx = 0; bitIdx < 8; bitIdx++) {
			uint32_t maskVal = -(crcVal & 1U);
			crcVal = (crcVal >> 1) ^ (0xedb88320U & maskVal);
		}
	}
	return ~crcVal;
}

static uint32_t calcFpuDot(uint32_t iterCount)
{
	float fpuAcc = 0.0f;
	float valX = 1.0001f;
	float valY = 0.9999f;
	uint32_t idx, outBits;
	if (iterCount == 0)
		iterCount = 1000;
	for (idx = 0; idx < iterCount; idx++) {
		fpuAcc = fpuAcc + valX * valY;
		valX += 0.00001f;
	}
	__asm__ volatile("fmv.x.w %0, %1" : "=r"(outBits) : "f"(fpuAcc));
	return outBits;
}

void rv33Main(uint32_t hartId)
{
	if (hartId != 0) {
		while (mboxState.readyFlag == 0) {}
		for (;;)
			mboxState.hart1Cnt++;
	}

	mboxState.misaVal    = readMisa();
	mboxState.mvendorId  = readMvendorId();
	mboxState.marchId    = readMarchId();
	mboxState.mimpId     = readMimpId();
	mboxState.mcauseVal  = 0;
	mboxState.mepcVal    = 0;
	mboxState.mtvalVal   = 0;
	mboxState.cmdCode    = 0;
	mboxState.seqNum     = 0;
	mboxState.statusCode = 0;
	mboxState.magicVal   = RV33_MAGIC;
	mboxState.readyFlag  = 1;

	for (;;) {
		mboxState.hart0Cnt++;
		uint32_t cmdVal = mboxState.cmdCode;
		if (cmdVal != 0) {
			uint32_t lenVal = mboxState.bufLen;
			if (lenVal > sizeof(rpcBuffer))
				lenVal = sizeof(rpcBuffer);

			if (cmdVal == 1) {
				mboxState.resWord0 = mboxState.argVal ^ 0xa5a55a5aU;
				mboxState.resWord1 = mboxState.hart0Cnt;
			} else if (cmdVal == 2) {
				mboxState.resWord0 = calcCrc32(rpcBuffer, lenVal);
				mboxState.resWord1 = lenVal;
			} else if (cmdVal == 3) {
				mboxState.resWord0 = calcFpuDot(mboxState.argVal);
				mboxState.resWord1 = mboxState.argVal;
			}
			mboxState.seqNum++;
			mboxState.statusCode = 0;
			mboxState.cmdCode = 0;
		}
	}
}
