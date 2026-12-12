#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/sched.h>
#include <linux/sched/mm.h>
#include <linux/mm.h>
#include <linux/dcache.h>
#include <linux/pid.h>
#include <linux/io.h>
#include <linux/highmem.h>
#include <asm/pgtable.h>

#define DEV_CLASS "mem_tool_class"
#define DEV_NAME  "RT-LZ"

struct mem_op {
	u32 pid;
	u32 pad;
	u64 addr;
	u64 buf;
	u64 size;
};

struct mod_op {
	u32 pid;
	u32 pad;
	u64 name;
	u64 out;
};

static dev_t mem_tool_dev_t;
static struct cdev mem_tool_cdev;
static struct class *mem_tool_class;
static struct device *mem_tool_device;

static unsigned long translate_linear_address(struct mm_struct *mm, unsigned long addr)
{
	pgd_t *pgd;
	pud_t *pud;
	pmd_t *pmd;
	pte_t *pte;
	unsigned long phys = 0;

	pgd = pgd_offset(mm, addr);
	if (pgd_none(*pgd) || pgd_bad(*pgd))
		return 0;
	pud = pud_offset(pgd, addr);
	if (pud_none(*pud) || pud_bad(*pud))
		return 0;
	pmd = pmd_offset(pud, addr);
	if (pmd_none(*pmd) || pmd_bad(*pmd))
		return 0;
	if (pmd_sect(*pmd)) {
		phys = pmd_val(*pmd) & PMD_MASK;
		if (phys)
			return phys + (addr & ~PMD_MASK);
		return 0;
	}
	pte = pte_offset_map(pmd, addr);
	if (!pte)
		return 0;
	if (pte_none(*pte) || !pte_present(*pte)) {
		pte_unmap(pte);
		return 0;
	}
	phys = pte_pfn(*pte) << PAGE_SHIFT;
	pte_unmap(pte);
	return phys ? phys + (addr & ~PAGE_MASK) : 0;
}

static int read_process_memory(pid_t pid, unsigned long addr, void __user *ubuf, size_t size)
{
	struct task_struct *task;
	struct mm_struct *mm;
	int ret = 0;

	task = pid_task(find_vpid(pid), PIDTYPE_PID);
	if (!task)
		return -EINVAL;
	mm = get_task_mm(task);
	if (!mm)
		return -EINVAL;

	down_read(&mm->mmap_sem);
	while (size) {
		unsigned long off = addr & ~PAGE_MASK;
		size_t chunk = min_t(size_t, size, PAGE_SIZE - off);
		unsigned long phys = translate_linear_address(mm, addr);
		void *map;

		if (!phys) {
			ret = -EFAULT;
			break;
		}
		map = ioremap_cache(phys & PAGE_MASK, PAGE_SIZE);
		if (!map) {
			ret = -EIO;
			break;
		}
		if (copy_to_user(ubuf, (char *)map + off, chunk)) {
			iounmap(map);
			ret = -EFAULT;
			break;
		}
		iounmap(map);
		ubuf += chunk;
		addr += chunk;
		size -= chunk;
	}
	up_read(&mm->mmap_sem);
	mmput(mm);
	return ret;
}

static int write_process_memory(pid_t pid, unsigned long addr, void __user *ubuf, size_t size)
{
	struct task_struct *task;
	struct mm_struct *mm;
	int ret = 0;

	task = pid_task(find_vpid(pid), PIDTYPE_PID);
	if (!task)
		return -EINVAL;
	mm = get_task_mm(task);
	if (!mm)
		return -EINVAL;

	down_read(&mm->mmap_sem);
	while (size) {
		unsigned long off = addr & ~PAGE_MASK;
		size_t chunk = min_t(size_t, size, PAGE_SIZE - off);
		unsigned long phys = translate_linear_address(mm, addr);
		void *map;

		if (!phys) {
			ret = -EFAULT;
			break;
		}
		map = ioremap_cache(phys & PAGE_MASK, PAGE_SIZE);
		if (!map) {
			ret = -EIO;
			break;
		}
		if (copy_from_user((char *)map + off, ubuf, chunk)) {
			iounmap(map);
			ret = -EFAULT;
			break;
		}
		iounmap(map);
		ubuf += chunk;
		addr += chunk;
		size -= chunk;
	}
	up_read(&mm->mmap_sem);
	mmput(mm);
	return ret;
}

static int get_module_base(struct mod_op *rop, unsigned long arg)
{
	struct task_struct *task;
	struct mm_struct *mm;
	struct vm_area_struct *vma;
	char name[256];
	char pathbuf[256];
	int found = 0;

	memset(name, 0, sizeof(name));
	if (copy_from_user(name, (void __user *)rop->name, sizeof(name) - 1))
		return -EFAULT;

	task = pid_task(find_vpid(rop->pid), PIDTYPE_PID);
	if (!task)
		return -EINVAL;
	mm = get_task_mm(task);
	if (!mm)
		return -EINVAL;

	down_read(&mm->mmap_sem);
	for (vma = mm->mmap; vma; vma = vma->vm_next) {
		char *p, *base;

		if (!vma->vm_file)
			continue;
		p = d_path(&vma->vm_file->f_path, pathbuf, sizeof(pathbuf));
		if (IS_ERR(p) || !p)
			continue;
		base = strrchr(p, '/');
		base = base ? base + 1 : p;
		if (!strcmp(base, name)) {
			rop->out = vma->vm_start;
			found = 1;
			break;
		}
	}
	up_read(&mm->mmap_sem);
	mmput(mm);

	if (copy_to_user((void __user *)arg, rop, sizeof(*rop)))
		return -EFAULT;
	return found ? 0 : -EINVAL;
}

static long dispatch_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct mem_op req;
	struct mod_op mreq;
	int ret;

	if (!access_ok(VERIFY_WRITE, (void __user *)arg, sizeof(req)))
		return -EFAULT;

	switch (cmd) {
	case 0x801:
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ret = read_process_memory((pid_t)req.pid, (unsigned long)req.addr,
					  (void __user *)req.buf, (size_t)req.size);
		return ret ? ret : 0;
	case 0x802:
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ret = write_process_memory((pid_t)req.pid, (unsigned long)req.addr,
					   (void __user *)req.buf, (size_t)req.size);
		return ret ? ret : 0;
	case 0x803:
		if (copy_from_user(&mreq, (void __user *)arg, sizeof(mreq)))
			return -EFAULT;
		ret = get_module_base(&mreq, arg);
		return ret;
	default:
		return -EINVAL;
	}
}

static int dispatch_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int dispatch_release(struct inode *inode, struct file *file)
{
	return 0;
}

static const struct file_operations dispatch_functions = {
	.owner = THIS_MODULE,
	.open = dispatch_open,
	.release = dispatch_release,
	.unlocked_ioctl = dispatch_ioctl,
	.compat_ioctl = dispatch_ioctl,
};

static int __init kernel_mem_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&mem_tool_dev_t, 0, 1, "mem_tool");
	if (ret < 0)
		return ret;

	cdev_init(&mem_tool_cdev, &dispatch_functions);
	mem_tool_cdev.owner = THIS_MODULE;
	ret = cdev_add(&mem_tool_cdev, mem_tool_dev_t, 1);
	if (ret < 0) {
		unregister_chrdev_region(mem_tool_dev_t, 1);
		return ret;
	}

	mem_tool_class = class_create(THIS_MODULE, DEV_CLASS);
	if (IS_ERR(mem_tool_class)) {
		cdev_del(&mem_tool_cdev);
		unregister_chrdev_region(mem_tool_dev_t, 1);
		return PTR_ERR(mem_tool_class);
	}

	mem_tool_device = device_create(mem_tool_class, NULL, mem_tool_dev_t, NULL, DEV_NAME);
	if (IS_ERR(mem_tool_device)) {
		class_destroy(mem_tool_class);
		cdev_del(&mem_tool_cdev);
		unregister_chrdev_region(mem_tool_dev_t, 1);
		return PTR_ERR(mem_tool_device);
	}

	pr_info("RTkernel: loaded, dev /dev/%s\n", DEV_NAME);
	return 0;
}

static void __exit kernel_mem_exit(void)
{
	device_destroy(mem_tool_class, mem_tool_dev_t);
	class_destroy(mem_tool_class);
	cdev_del(&mem_tool_cdev);
	unregister_chrdev_region(mem_tool_dev_t, 1);
	pr_info("RTkernel: unloaded\n");
}

module_init(kernel_mem_init);
module_exit(kernel_mem_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("process memory tool (mem_tool_class)");
