/*
* Copyright 2026, air/OS. All rights reserved.
* Distributed under the terms of the MIT License.
*/
//!
//! \file     mos_shm_haiku.h
//! \brief    System V shared memory for the media driver on Haiku
//! \details  Haiku has System V semaphores but no shared memory segments.
//!           The driver keeps its dual VDBox workload counters in one, to
//!           balance the two video engines between processes; on Haiku each
//!           process balances on its own: a segment is a block of the
//!           process's memory per key, with a count of attachments.
//!
#ifndef __MOS_SHM_HAIKU_H__
#define __MOS_SHM_HAIKU_H__

#include <sys/ipc.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

struct shmid_ds
{
    size_t shm_segsz;
    int    shm_nattch;
};

struct MosHaikuShmSegment
{
    bool   used;
    bool   removed;
    key_t  key;
    size_t size;
    void  *memory;
    int    attached;
};

#define MOS_HAIKU_SHM_SEGMENTS 16

// inline functions: one table and lock for the whole library
inline pthread_mutex_t *MosHaikuShmLock()
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    return &lock;
}

inline MosHaikuShmSegment *MosHaikuShmSegments()
{
    static MosHaikuShmSegment segments[MOS_HAIKU_SHM_SEGMENTS];
    return segments;
}

inline void MosHaikuShmFreeUnused(MosHaikuShmSegment *segment)
{
    if (segment->removed && segment->attached == 0)
    {
        free(segment->memory);
        *segment = MosHaikuShmSegment();
    }
}

inline int shmget(key_t key, size_t size, int flags)
{
    MosHaikuShmSegment *segments = MosHaikuShmSegments();
    int id = -1, unused = -1;
    pthread_mutex_lock(MosHaikuShmLock());
    for (int i = 0; i < MOS_HAIKU_SHM_SEGMENTS; i++)
    {
        if (segments[i].used && !segments[i].removed && key != IPC_PRIVATE
            && segments[i].key == key)
        {
            id = i;
            break;
        }
        if (!segments[i].used && unused < 0)
            unused = i;
    }
    if (id >= 0 && segments[id].size < size)
    {
        id = -1;
        errno = EINVAL;
    }
    else if (id < 0 && !(flags & IPC_CREAT))
        errno = ENOENT;
    else if (id < 0 && unused < 0)
        errno = ENOSPC;
    else if (id < 0)
    {
        void *memory = calloc(1, size);
        if (memory == nullptr)
            errno = ENOMEM;
        else
        {
            segments[unused].used     = true;
            segments[unused].removed  = false;
            segments[unused].key      = key;
            segments[unused].size     = size;
            segments[unused].memory   = memory;
            segments[unused].attached = 0;
            id = unused;
        }
    }
    pthread_mutex_unlock(MosHaikuShmLock());
    return id;
}

inline void *shmat(int id, const void *, int)
{
    MosHaikuShmSegment *segments = MosHaikuShmSegments();
    void *memory = (void *)-1;
    pthread_mutex_lock(MosHaikuShmLock());
    if (id >= 0 && id < MOS_HAIKU_SHM_SEGMENTS && segments[id].used)
    {
        segments[id].attached++;
        memory = segments[id].memory;
    }
    else
        errno = EINVAL;
    pthread_mutex_unlock(MosHaikuShmLock());
    return memory;
}

inline int shmdt(const void *address)
{
    MosHaikuShmSegment *segments = MosHaikuShmSegments();
    int result = -1;
    pthread_mutex_lock(MosHaikuShmLock());
    for (int i = 0; i < MOS_HAIKU_SHM_SEGMENTS; i++)
    {
        if (segments[i].used && segments[i].memory == address
            && segments[i].attached > 0)
        {
            segments[i].attached--;
            MosHaikuShmFreeUnused(&segments[i]);
            result = 0;
            break;
        }
    }
    if (result != 0)
        errno = EINVAL;
    pthread_mutex_unlock(MosHaikuShmLock());
    return result;
}

inline int shmctl(int id, int command, struct shmid_ds *info)
{
    MosHaikuShmSegment *segments = MosHaikuShmSegments();
    int result = -1;
    pthread_mutex_lock(MosHaikuShmLock());
    if (id < 0 || id >= MOS_HAIKU_SHM_SEGMENTS || !segments[id].used)
        errno = EINVAL;
    else if (command == IPC_STAT && info != nullptr)
    {
        info->shm_segsz  = segments[id].size;
        info->shm_nattch = segments[id].attached;
        result = 0;
    }
    else if (command == IPC_RMID)
    {
        segments[id].removed = true;
        MosHaikuShmFreeUnused(&segments[id]);
        result = 0;
    }
    else
        errno = EINVAL;
    pthread_mutex_unlock(MosHaikuShmLock());
    return result;
}

#endif  // __MOS_SHM_HAIKU_H__
