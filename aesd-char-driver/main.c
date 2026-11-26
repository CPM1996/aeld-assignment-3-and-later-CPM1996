/**
 * @file aesdchar.c
 * @brief Functions and data related to the AESD char driver implementation
 *
 * Based on the implementation of the "scull" device driver, found in
 * Linux Device Drivers example code.
 *
 * @author Dan Walkes
 * @date 2019-10-22
 * @copyright Copyright (c) 2019
 *
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/cdev.h>
#include <linux/fs.h> // file_operations
#include "aesdchar.h"
int aesd_major =   0; // use dynamic major
int aesd_minor =   0;

MODULE_AUTHOR("CPM1996");
MODULE_LICENSE("Dual BSD/GPL");

static ssize_t aesd_addEntry(char *buf, size_t count);

int aesd_init_module(void);
void aesd_cleanup_module(void);

int aesd_open(struct inode *inode, struct file *filp);
int aesd_release(struct inode *inode, struct file *filp);
ssize_t aesd_read(struct file *filp, char __user *buf, size_t count, loff_t *f_pos);
ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count, loff_t *f_pos);


struct aesd_dev aesd_device;

int aesd_open(struct inode *inode, struct file *filp)
{
    PDEBUG("open");
    /**
     * TODO: handle open
     */
    return 0;
}

int aesd_release(struct inode *inode, struct file *filp)
{
    PDEBUG("release");
    /**
     * TODO: handle release
     */
    return 0;
}

ssize_t aesd_read(struct file *filp, char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval = 0;
    PDEBUG("read %zu bytes with offset %lld",count,*f_pos);
    /**
     * TODO: handle read
     */
    unsigned int remainingOffset = count;
    unsigned int currentPos = 0;
    unsigned char currentIndex ;
    struct aesd_circular_buffer *kBuffer;
    struct aesd_buffer_entry *currentEntry;
    bool bufferFull;

    do
    {
        if((f_pos) && (*f_pos > 2*AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED))
        {
            retval = -EINVAL;
            break;
        }

        if (mutex_lock_interruptible(&aesd_device.mutex))
		    return -ERESTARTSYS;

        kBuffer = &aesd_device.circBuffer;
        currentIndex = kBuffer->out_offs;
        bufferFull = kBuffer->full;

        if((f_pos) && (*f_pos > 0))
        {
            currentIndex = (*f_pos + kBuffer->out_offs) % AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED;
            PDEBUG("%s (%u): resuming read from %u\n", __FUNCTION__, __LINE__, currentIndex);

            if(currentIndex == kBuffer->in_offs)
            {
                PDEBUG("%s (%u): buffer already read\n", __FUNCTION__, __LINE__);
                retval = 0;
                goto read_mutex_locked;
            }
        }

        while(remainingOffset >= 0)
        {
            currentEntry = &kBuffer->entry[currentIndex];
            if((currentIndex == kBuffer->in_offs) && (!bufferFull))
            {
                PDEBUG("%s (%u): no more entries to read\n", __FUNCTION__, __LINE__);
                break;
            }
            else if (remainingOffset < currentEntry->size)
            {
                // copy_to_user(&buf[currentPos], currentEntry->buffptr, remainingOffset);
                // currentPos += remainingOffset;
                PDEBUG("%s (%u): not enough remaining space\n", __FUNCTION__, __LINE__);
                break;
            }

            if(copy_to_user(&buf[currentPos], currentEntry->buffptr, currentEntry->size))
            {
                retval = -EFAULT;
                goto read_mutex_locked;
            }
            
            PDEBUG("%s (%u): copying entry %u of size %lu\n", __FUNCTION__, __LINE__, currentIndex, currentEntry->size);
            currentPos += currentEntry->size;
            retval = currentPos;

            bufferFull = false;
            remainingOffset -= currentEntry->size;
            currentIndex++;
            if(currentIndex >= AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED)
            {
                currentIndex = 0;
            }

            // kBuffer->full = false;
            // kBuffer->out_offs = currentIndex;

            // kfree(currentEntry->buffptr);
            // currentEntry->buffptr = NULL;
            // currentEntry->size = 0;
        }

        *f_pos = currentIndex + AESDCHAR_MAX_WRITE_OPERATIONS_SUPPORTED - kBuffer->out_offs;
        
        PDEBUG("%s (%u): read %lu bytes\n", __FUNCTION__, __LINE__, retval);

read_mutex_locked:
        mutex_unlock(&aesd_device.mutex);
    } while(0);
    return retval;
}

static ssize_t aesd_addEntry(char *buf, size_t count)
{
    ssize_t retval = -ENOMEM;
    struct aesd_buffer_entry newEntry;
    struct aesd_buffer_entry entryToRemove = {0};

    size_t totalSize;

    do
    {
        // Append new content to existing one, works for empty tempBuff
        totalSize = aesd_device.tempBuffSize + count;
        newEntry.size =  totalSize;
        newEntry.buffptr = krealloc(aesd_device.tempBuff, totalSize, GFP_KERNEL);
        if(newEntry.buffptr == NULL)
        {
            return 1;
        }

        memcpy((void *)&newEntry.buffptr[aesd_device.tempBuffSize], buf, count);

        // All content has been moved to new entry, mark tempBuff as empty
        aesd_device.tempBuff = NULL;
        aesd_device.tempBuffSize = 0;

        // If buffer is full, get oldest element before adding new one
        if(aesd_device.circBuffer.full)
        {
            entryToRemove = aesd_device.circBuffer.entry[aesd_device.circBuffer.in_offs];
        }

        PDEBUG("%s (%u): adding entry at address %p\n", __FUNCTION__, __LINE__, newEntry.buffptr);
        aesd_circular_buffer_add_entry(&aesd_device.circBuffer, &newEntry);
        
        // Remove oldest entry overwritten by new one
        if(entryToRemove.buffptr)
        {
            PDEBUG("%s (%u): Removing entry at address %p\n", __FUNCTION__, __LINE__, entryToRemove.buffptr);
            kfree(entryToRemove.buffptr);
        }

        retval = 0;
    } while(0);

    return retval;
}

ssize_t aesd_write(struct file *filp, const char __user *buf, size_t count,
                loff_t *f_pos)
{
    ssize_t retval = -ENOMEM;
    PDEBUG("write %zu bytes with offset %lld",count,*f_pos);
    /**
     * TODO: handle write
     */

    char *kBuf;
    unsigned int startPos;
    unsigned int i;
    size_t totalSize;
    
    do
    {
        if (mutex_lock_interruptible(&aesd_device.mutex))
		    return -ERESTARTSYS;

        if((aesd_device.currentFilp) && (aesd_device.currentFilp != filp))
        {
            PDEBUG("%s (%u): filp %p doesn't match %p\n", __FUNCTION__, __LINE__, filp, aesd_device.currentFilp);
            retval = -EAGAIN;
            goto write_mutex_locked;
        }

        kBuf = kmalloc(count+1, GFP_KERNEL);
        if(!kBuf)
        {
            goto write_mutex_locked;
        }

        if(copy_from_user(kBuf, buf, count))
        {
            retval = -EFAULT;
            goto write_buf_kcopy;
        }
        kBuf[count] = 0;

        PDEBUG("%s (%u): writing '%s' (%lu)\n", __FUNCTION__, __LINE__, kBuf, count);

        for(i = 0, startPos = 0; i < count; i++)
        {
            if(kBuf[i] == '\n')
            {
                PDEBUG("%s (%u): found \\n at %u. Adding to circ buffer\n", __FUNCTION__, __LINE__, i);
                retval = aesd_addEntry(&kBuf[startPos], i+1 - startPos);
                startPos = i+1;
                aesd_device.currentFilp = NULL;
            }
        }

        if(kBuf[count-1] != '\n')
        {
            totalSize = aesd_device.tempBuffSize + count - startPos;
            aesd_device.tempBuff = krealloc(aesd_device.tempBuff, totalSize, GFP_KERNEL);
            if(aesd_device.tempBuff == NULL)
            {
                goto write_buf_kcopy;
            }

            PDEBUG("%s (%u): Storing partial string '%s'\n", __FUNCTION__, __LINE__, &kBuf[startPos]);

            memcpy(&aesd_device.tempBuff[aesd_device.tempBuffSize], &kBuf[startPos], count - startPos);
            aesd_device.tempBuffSize = totalSize;
            aesd_device.currentFilp = filp;
            PDEBUG("%s (%u): Writing reserved to filp %p\n", __FUNCTION__, __LINE__, filp);
        }

        retval = count;
write_buf_kcopy:
        kfree(kBuf);
write_mutex_locked:
        mutex_unlock(&aesd_device.mutex);
    } while(0);

    return retval;
}
struct file_operations aesd_fops = {
    .owner =    THIS_MODULE,
    .read =     aesd_read,
    .write =    aesd_write,
    .open =     aesd_open,
    .release =  aesd_release,
};

static int aesd_setup_cdev(struct aesd_dev *dev)
{
    int err, devno = MKDEV(aesd_major, aesd_minor);

    cdev_init(&dev->cdev, &aesd_fops);
    dev->cdev.owner = THIS_MODULE;
    dev->cdev.ops = &aesd_fops;
    err = cdev_add (&dev->cdev, devno, 1);
    if (err) {
        printk(KERN_ERR "Error %d adding aesd cdev", err);
    }
    return err;
}



int aesd_init_module(void)
{
    PDEBUG("aesd_init_module");
    dev_t dev = 0;
    int result;
    result = alloc_chrdev_region(&dev, aesd_minor, 1,
            "aesdchar");
    aesd_major = MAJOR(dev);
    if (result < 0) {
        printk(KERN_WARNING "Can't get major %d\n", aesd_major);
        return result;
    }
    memset(&aesd_device,0,sizeof(struct aesd_dev));

    /**
     * TODO: initialize the AESD specific portion of the device
     */
    aesd_circular_buffer_init(&aesd_device.circBuffer);
    mutex_init(&aesd_device.mutex);

    result = aesd_setup_cdev(&aesd_device);

    if( result ) {
        unregister_chrdev_region(dev, 1);
    }
    PDEBUG("aesd_init_module DONE");
    return result;

}

void aesd_cleanup_module(void)
{
    PDEBUG("aesd_cleanup_module");
    dev_t devno = MKDEV(aesd_major, aesd_minor);

    cdev_del(&aesd_device.cdev);

    /**
     * TODO: cleanup AESD specific poritions here as necessary
     */
    int index;
    struct aesd_buffer_entry *entry;

    mutex_destroy(&aesd_device.mutex);
    AESD_CIRCULAR_BUFFER_FOREACH(entry, &aesd_device.circBuffer, index)
    {
        if(entry->buffptr)
        {
            PDEBUG("aesd_cleanup_module: deleting entry %p\n", entry->buffptr);
            kfree(entry->buffptr);
            entry->buffptr = NULL;
        }
        entry->size = 0;
    }

    unregister_chrdev_region(devno, 1);
    PDEBUG("aesd_cleanup_module DONE");
}



module_init(aesd_init_module);
module_exit(aesd_cleanup_module);
