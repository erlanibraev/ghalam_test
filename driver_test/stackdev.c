// SPDX-License-Identifier: GPL-2.0
/*
 * stackdev - простой символьный драйвер, реализующий стек целых чисел.
 *
 * write() -> push(int)
 * read()  -> pop(int)
 *
 * Размер стека: 16 элементов.
 *  - Пустой стек + read  => -EINVAL
 *  - Полный стек + write => -ENOMEM
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/version.h>

#define DEVICE_NAME  "stackdev"
#define CLASS_NAME   "stackdev_class"
#define STACK_MAX    16

static dev_t           dev_number;
static struct cdev     stack_cdev;
static struct class   *stack_class;
static struct device  *stack_device;

static int            *stack_buf;     /* выделяется через kmalloc */
static int             stack_top;     /* кол-во элементов в стеке */
static DEFINE_MUTEX(stack_lock);

static int stackdev_open(struct inode *inode, struct file *file)
{
    return 0;
}

static int stackdev_release(struct inode *inode, struct file *file)
{
    return 0;
}

/*
 * read() -> pop. Отдаёт верхний элемент (sizeof(int) байт).
 * Если стек пуст -> -EINVAL.
 */
static ssize_t stackdev_read(struct file *file, char __user *buf,
                             size_t count, loff_t *ppos)
{
    int value;
    ssize_t ret;

    if (count < sizeof(int))
        return -EINVAL;

    if (mutex_lock_interruptible(&stack_lock))
        return -ERESTARTSYS;

    if (stack_top == 0) {
        ret = -EINVAL;
        goto out;
    }

    value = stack_buf[--stack_top];

    if (copy_to_user(buf, &value, sizeof(int))) {
        /* откатываем pop при ошибке копирования */
        stack_buf[stack_top++] = value;
        ret = -EFAULT;
        goto out;
    }

    ret = sizeof(int);
    pr_info("stackdev: pop %d (top=%d)\n", value, stack_top);

out:
    mutex_unlock(&stack_lock);
    return ret;
}

/*
 * write() -> push. Принимает sizeof(int) байт.
 * Если стек полон -> -ENOMEM.
 */
static ssize_t stackdev_write(struct file *file, const char __user *buf,
                              size_t count, loff_t *ppos)
{
    int value;
    ssize_t ret;

    if (count < sizeof(int))
        return -EINVAL;

    if (copy_from_user(&value, buf, sizeof(int)))
        return -EFAULT;

    if (mutex_lock_interruptible(&stack_lock))
        return -ERESTARTSYS;

    if (stack_top >= STACK_MAX) {
        ret = -ENOMEM;
        goto out;
    }

    stack_buf[stack_top++] = value;
    ret = sizeof(int);
    pr_info("stackdev: push %d (top=%d)\n", value, stack_top);

out:
    mutex_unlock(&stack_lock);
    return ret;
}

static const struct file_operations stackdev_fops = {
    .owner   = THIS_MODULE,
    .open    = stackdev_open,
    .release = stackdev_release,
    .read    = stackdev_read,
    .write   = stackdev_write,
};

static int __init stackdev_init(void)
{
    int ret;

    stack_buf = kmalloc(sizeof(int) * STACK_MAX, GFP_KERNEL);
    if (!stack_buf)
        return -ENOMEM;
    stack_top = 0;

    ret = alloc_chrdev_region(&dev_number, 0, 1, DEVICE_NAME);
    if (ret < 0)
        goto err_free;

    cdev_init(&stack_cdev, &stackdev_fops);
    stack_cdev.owner = THIS_MODULE;

    ret = cdev_add(&stack_cdev, dev_number, 1);
    if (ret < 0)
        goto err_unreg;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    stack_class = class_create(CLASS_NAME);
#else
    stack_class = class_create(THIS_MODULE, CLASS_NAME);
#endif
    if (IS_ERR(stack_class)) {
        ret = PTR_ERR(stack_class);
        goto err_cdev;
    }

    stack_device = device_create(stack_class, NULL, dev_number,
                                 NULL, DEVICE_NAME);
    if (IS_ERR(stack_device)) {
        ret = PTR_ERR(stack_device);
        goto err_class;
    }

    pr_info("stackdev: loaded, major=%d minor=%d\n",
            MAJOR(dev_number), MINOR(dev_number));
    return 0;

err_class:
    class_destroy(stack_class);
err_cdev:
    cdev_del(&stack_cdev);
err_unreg:
    unregister_chrdev_region(dev_number, 1);
err_free:
    kfree(stack_buf);
    return ret;
}

static void __exit stackdev_exit(void)
{
    device_destroy(stack_class, dev_number);
    class_destroy(stack_class);
    cdev_del(&stack_cdev);
    unregister_chrdev_region(dev_number, 1);
    kfree(stack_buf);
    pr_info("stackdev: unloaded\n");
}

module_init(stackdev_init);
module_exit(stackdev_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Ghalam");
MODULE_DESCRIPTION("Simple stack character device driver");
MODULE_VERSION("1.0");
