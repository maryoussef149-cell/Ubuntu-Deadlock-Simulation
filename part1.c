#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/lockdep.h>

// 1. MODULE metadata
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Mariam Ayman");
MODULE_DESCRIPTION("Deadlock demo for Lockdep");

// 2. two account locks
static DEFINE_MUTEX(account_A_lock);
static DEFINE_MUTEX(account_B_lock);

// 3. two thread pointers
static struct task_struct *transaction_thread1;
static struct task_struct *transaction_thread2;

// 4. Transaction 1: Acquires A then B
static int transaction1_fn(void *data)
{
    printk(KERN_INFO "Transaction 1: Trying to lock Account A\n");
    mutex_lock_nested(&account_A_lock, 0);
    printk(KERN_INFO "Transaction 1: Locked Account A\n");

    msleep(100); 

    printk(KERN_INFO "Transaction 1: Trying to lock Account B\n");
    mutex_lock_nested(&account_B_lock, 0); // Deadlock happens here
    printk(KERN_INFO "Transaction 1: Locked Account B\n");

    mutex_unlock(&account_B_lock);
    mutex_unlock(&account_A_lock);
    return 0;
}

// 5. Reverse order triggers Lockdep
static int transaction2_fn(void *data)
{
    printk(KERN_INFO "Transaction 2: Trying to lock Account B\n");
    mutex_lock_nested(&account_B_lock, 0);
    printk(KERN_INFO "Transaction 2: Locked Account B\n");

    msleep(100);

    printk(KERN_INFO "Transaction 2: Trying to lock Account A\n");
    mutex_lock_nested(&account_A_lock, 0); // Deadlock happens here
    printk(KERN_INFO "Transaction 2: Locked Account A\n");

    mutex_unlock(&account_A_lock);
    mutex_unlock(&account_B_lock);
    return 0;
}

// 6. Launch both threads
static int __init account_deadlock_init(void)
{
    printk(KERN_INFO "Loading Account Deadlock Module...\n");

    transaction_thread1 = kthread_run(transaction1_fn, NULL, "trans_thread1");
    transaction_thread2 = kthread_run(transaction2_fn, NULL, "trans_thread2");

    return 0;
}

// 7. Exit function
static void __exit account_deadlock_exit(void)
{
    printk(KERN_INFO "Unloading Account Deadlock Module\n");
}

// 8. Module entry points
module_init(account_deadlock_init);
module_exit(account_deadlock_exit);
