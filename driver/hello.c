#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

static int __init hello_init(void)
{
	pr_info("hello_ko: loaded, abi test\n");
	return 0;
}

static void __exit hello_exit(void)
{
	pr_info("hello_ko: unloaded\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ABI test module for SM-A325F Aigis kernel");
