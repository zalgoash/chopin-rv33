#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/mutex.h>

#define SCP_TCM_PHYS   0x10500000UL
#define SCP_TCM_SIZE   0x180000UL
#define SCP_CORE0_PHYS 0x10730000UL
#define SCP_CORE1_PHYS 0x10740000UL
#define MAX_IO_CHUNK   4096U

extern int scp_awake_lock(void *scpId);

static void __iomem *scpTcmBase;
static void __iomem *scpCore0Base;
static void __iomem *scpCore1Base;
static struct kobject *rv33Kobj;
static DEFINE_MUTEX(rv33Lock);

static const u32 demoPayload[] = {
	0x00000297, 0x0c028293, 0x52563337, 0x33330313,
	0x0062a023, 0x00000393, 0x00138393, 0x0072a223,
	0xff9ff06f,
};

static void haltCores(void)
{
	if (readl(scpCore0Base + 0x70) != 0)
		scp_awake_lock((void *)0);
	writel(1, scpCore0Base + 0x04);
	writel(1, scpCore1Base + 0x04);
	wmb();
	dsb(sy);
	mdelay(1);
}

static void startCores(bool smpMode)
{
	writel(1, scpCore0Base + 0x00);
	if (smpMode)
		writel(1, scpCore1Base + 0x00);
	wmb();
	dsb(sy);
}

static ssize_t tcmRead(struct file *filePtr, char __user *userBuf,
		       size_t byteCount, loff_t *posPtr)
{
	u32 *tmpBuf;
	size_t idx, wordCount;
	loff_t curPos = *posPtr;

	if (curPos < 0 || curPos >= SCP_TCM_SIZE || (curPos & 3) || (byteCount & 3))
		return -EINVAL;
	if (byteCount > SCP_TCM_SIZE - curPos)
		byteCount = SCP_TCM_SIZE - curPos;
	if (byteCount > MAX_IO_CHUNK)
		byteCount = MAX_IO_CHUNK;
	if (!byteCount)
		return 0;

	tmpBuf = kmalloc(byteCount, GFP_KERNEL);
	if (!tmpBuf)
		return -ENOMEM;

	mutex_lock(&rv33Lock);
	wordCount = byteCount / 4;
	for (idx = 0; idx < wordCount; idx++)
		tmpBuf[idx] = readl(scpTcmBase + curPos + idx * 4);
	mutex_unlock(&rv33Lock);

	if (copy_to_user(userBuf, tmpBuf, byteCount)) {
		kfree(tmpBuf);
		return -EFAULT;
	}
	kfree(tmpBuf);
	*posPtr = curPos + byteCount;
	return byteCount;
}

static ssize_t tcmWrite(struct file *filePtr, const char __user *userBuf,
			size_t byteCount, loff_t *posPtr)
{
	u32 *tmpBuf;
	size_t idx, wordCount;
	loff_t curPos = *posPtr;

	if (curPos < 0 || curPos >= SCP_TCM_SIZE || (curPos & 3) || (byteCount & 3))
		return -EINVAL;
	if (byteCount > SCP_TCM_SIZE - curPos)
		byteCount = SCP_TCM_SIZE - curPos;
	if (byteCount > MAX_IO_CHUNK)
		byteCount = MAX_IO_CHUNK;
	if (!byteCount)
		return 0;

	tmpBuf = kmalloc(byteCount, GFP_KERNEL);
	if (!tmpBuf)
		return -ENOMEM;

	if (copy_from_user(tmpBuf, userBuf, byteCount)) {
		kfree(tmpBuf);
		return -EFAULT;
	}

	mutex_lock(&rv33Lock);
	wordCount = byteCount / 4;
	for (idx = 0; idx < wordCount; idx++)
		writel(tmpBuf[idx], scpTcmBase + curPos + idx * 4);
	wmb();
	dsb(sy);
	mutex_unlock(&rv33Lock);

	kfree(tmpBuf);
	*posPtr = curPos + byteCount;
	return byteCount;
}

static loff_t tcmSeek(struct file *filePtr, loff_t offsetVal, int whenceVal)
{
	return fixed_size_llseek(filePtr, offsetVal, whenceVal, SCP_TCM_SIZE);
}

static const struct file_operations rv33TcmFops = {
	.owner  = THIS_MODULE,
	.read   = tcmRead,
	.write  = tcmWrite,
	.llseek = tcmSeek,
};

static struct miscdevice rv33TcmMisc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name  = "rv33_tcm",
	.fops  = &rv33TcmFops,
	.mode  = 0600,
};

static ssize_t statusShow(struct kobject *kobjPtr,
			  struct kobj_attribute *attrPtr, char *outBuf)
{
	u32 c0St, c0Pc, c0Lr, c0Sp;
	u32 c1St, c1Pc, c1Lr, c1Sp;
	u32 vecWord, magicWord, hart0Word, hart1Word;

	mutex_lock(&rv33Lock);
	c0St = readl(scpCore0Base + 0x70);
	c0Pc = readl(scpCore0Base + 0x80);
	c0Lr = readl(scpCore0Base + 0x84);
	c0Sp = readl(scpCore0Base + 0x88);
	c1St = readl(scpCore1Base + 0x70);
	c1Pc = readl(scpCore1Base + 0x80);
	c1Lr = readl(scpCore1Base + 0x84);
	c1Sp = readl(scpCore1Base + 0x88);
	vecWord   = readl(scpTcmBase + 0x00);
	magicWord = readl(scpTcmBase + 0x100);
	hart0Word = readl(scpTcmBase + 0x104);
	hart1Word = readl(scpTcmBase + 0x108);
	mutex_unlock(&rv33Lock);

	return scnprintf(outBuf, PAGE_SIZE,
		"core0 status=%08x pc=%08x lr=%08x sp=%08x\n"
		"core1 status=%08x pc=%08x lr=%08x sp=%08x\n"
		"tcm vec=%08x magic=%08x h0=%08x h1=%08x\n",
		c0St, c0Pc, c0Lr, c0Sp,
		c1St, c1Pc, c1Lr, c1Sp,
		vecWord, magicWord, hart0Word, hart1Word);
}

static ssize_t cmdStore(struct kobject *kobjPtr,
			struct kobj_attribute *attrPtr,
			const char *sysBuf, size_t byteCount)
{
	int idx;

	mutex_lock(&rv33Lock);
	if (sysfs_streq(sysBuf, "halt")) {
		haltCores();
	} else if (sysfs_streq(sysBuf, "start")) {
		startCores(false);
	} else if (sysfs_streq(sysBuf, "startBoth")) {
		startCores(true);
	} else if (sysfs_streq(sysBuf, "demo")) {
		haltCores();
		writel(0x0400006f, scpTcmBase + 0x00);
		for (idx = 0; idx < ARRAY_SIZE(demoPayload); idx++)
			writel(demoPayload[idx], scpTcmBase + 0x40 + idx * 4);
		writel(0, scpTcmBase + 0x100);
		writel(0, scpTcmBase + 0x104);
		writel(0, scpTcmBase + 0x108);
		wmb();
		dsb(sy);
		startCores(false);
	} else {
		mutex_unlock(&rv33Lock);
		return -EINVAL;
	}
	mutex_unlock(&rv33Lock);
	return byteCount;
}

static struct kobj_attribute attrStatus = __ATTR(status, 0400, statusShow, NULL);
static struct kobj_attribute attrCmd    = __ATTR(cmd, 0200, NULL, cmdStore);

static struct attribute *rv33Attrs[] = {
	&attrStatus.attr,
	&attrCmd.attr,
	NULL,
};

static struct attribute_group rv33Group = {
	.attrs = rv33Attrs,
};

static int __init rv33CtlInit(void)
{
	int retVal;

	scpTcmBase   = ioremap(SCP_TCM_PHYS, SCP_TCM_SIZE);
	scpCore0Base = ioremap(SCP_CORE0_PHYS, 0x1000);
	scpCore1Base = ioremap(SCP_CORE1_PHYS, 0x1000);
	if (!scpTcmBase || !scpCore0Base || !scpCore1Base) {
		retVal = -ENOMEM;
		goto errUnmap;
	}

	retVal = misc_register(&rv33TcmMisc);
	if (retVal)
		goto errUnmap;

	rv33Kobj = kobject_create_and_add("rv33", kernel_kobj);
	if (!rv33Kobj) {
		retVal = -ENOMEM;
		goto errMisc;
	}

	retVal = sysfs_create_group(rv33Kobj, &rv33Group);
	if (retVal)
		goto errKobj;

	pr_info("rv33ctl ready\n");
	return 0;

errKobj:
	kobject_put(rv33Kobj);
errMisc:
	misc_deregister(&rv33TcmMisc);
errUnmap:
	if (scpCore1Base) iounmap(scpCore1Base);
	if (scpCore0Base) iounmap(scpCore0Base);
	if (scpTcmBase)   iounmap(scpTcmBase);
	return retVal;
}

static void __exit rv33CtlExit(void)
{
	sysfs_remove_group(rv33Kobj, &rv33Group);
	kobject_put(rv33Kobj);
	misc_deregister(&rv33TcmMisc);
	iounmap(scpCore1Base);
	iounmap(scpCore0Base);
	iounmap(scpTcmBase);
	pr_info("rv33ctl exit\n");
}

module_init(rv33CtlInit);
module_exit(rv33CtlExit);
MODULE_LICENSE("GPL");
