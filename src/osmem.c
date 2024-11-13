// SPDX-License-Identifier: BSD-3-Clause

#include <sys/mman.h>
#include <unistd.h>
#include <string.h>
#include <stddef.h>
#include "osmem.h"
#include "block_meta.h"
#define PRAG_MMAP (128 * 1024)
#define ALIGNMENT 8
#define ALIGN(size) (((size) + (ALIGNMENT-1)) & ~(ALIGNMENT-1))
#define MIN(a, b) ((a < b) ? (a) : (b))
struct block_meta *head;
struct block_meta *block_for_mmap;


void split_block(struct block_meta *block, size_t size)
{
	struct block_meta *new_block = (struct block_meta *) ((char *) block + size);

	new_block->size = block->size - size;
	new_block->prev = block;
	new_block->next = block->next;
	new_block->status = STATUS_FREE;
	block->size = size;
	block->next = new_block;
	if (new_block->next)
		new_block->next->prev = block;
}


void coalesce(void)
{
	struct block_meta *tmp = head;

	while (tmp) {
		if (tmp->status == STATUS_FREE && tmp->next && tmp->next->status == STATUS_FREE) {
			tmp->size += tmp->next->size + ALIGN(sizeof(struct block_meta));
			tmp->next = tmp->next->next;
				if (tmp->next)
					tmp->next->prev = tmp;
		} else {
			tmp = tmp->next;
		}
	}
}

struct block_meta *find_best_block(size_t size)
{
	coalesce();

	struct block_meta *iter = head;
	struct block_meta *best_block = NULL;

	while (iter) {
		if (iter->status == STATUS_FREE && iter->size >= size) {
			if (!best_block || iter->size < best_block->size)
				best_block = iter;
		}
			iter = iter->next;
	}
	return best_block;
}

struct block_meta *heap_preallocate(size_t size)
{
	int prag = getpagesize();

	if (size)
		prag = PRAG_MMAP;
	struct block_meta *block_prealloc = (struct block_meta *)sbrk(PRAG_MMAP);

	if (block_prealloc == (void *)-1)
		return NULL;

	block_prealloc->size = prag - ALIGN(sizeof(struct block_meta));
	block_prealloc->status = STATUS_ALLOC;
	block_prealloc->next = block_prealloc->prev = NULL;
	if (!head)
		head = block_prealloc;

	return block_prealloc;
}

struct block_meta *expand(size_t size)
{
	struct block_meta *iter = head;

	while (iter && iter->next)
		iter = iter->next;
	if (iter && iter->status == STATUS_FREE) {
		void *ptr = sbrk(size - iter->size);

		if (ptr == (void *) -1)
			return NULL;
		iter->status = STATUS_ALLOC;
		iter->size = size;
		return iter;
	}

	struct block_meta *tmp_block = (struct block_meta *)sbrk(size + ALIGN(sizeof(struct block_meta)));

	if (tmp_block == (void *) -1)
		return NULL;
	tmp_block->size = size;
	tmp_block->status = STATUS_ALLOC;
	tmp_block->next = NULL;
	tmp_block->prev = iter;
	if (iter)
		iter->next = tmp_block;
	else
		head = tmp_block;
	return tmp_block;
}

int cnt_malloc;

void *os_malloc(size_t size)
{
    /* TODO: Implement os_malloc */
	if (size == 0)
		return NULL;
	size = ALIGN(size);

	if (size + ALIGN(sizeof(struct block_meta)) >= PRAG_MMAP) {
		struct block_meta *block_mmap =  (struct block_meta *)mmap(NULL, size + ALIGN(sizeof(struct block_meta)),
		PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (block_mmap == (void *) -1)
			return NULL;
		block_mmap->size = size;
		block_mmap->status = STATUS_MAPPED;
		block_mmap->next = block_mmap->prev = NULL;
		if (!block_for_mmap) {
			block_for_mmap = block_mmap;
		} else {
			struct block_meta *iter_mmap = block_for_mmap;

			while (iter_mmap->next)
				iter_mmap = iter_mmap->next;
			block_mmap->prev = iter_mmap;
			iter_mmap->next = block_mmap;
		}
		return (void *)(block_mmap + 1);
	}

	if (cnt_malloc == 0) {
		cnt_malloc = 1;
		struct block_meta *block_sbrk = heap_preallocate(1);

		head = block_sbrk;
		return (void *)(block_sbrk + 1);
	}

	if (cnt_malloc == 1) {
		struct block_meta *block_sbrk = find_best_block(size);

		if (block_sbrk) {
			if (block_sbrk->size >= (size + ALIGN(sizeof(struct block_meta)) + ALIGN(1)))
				split_block(block_sbrk, size + ALIGN(sizeof(struct block_meta)));
			block_sbrk->status = STATUS_ALLOC;
			return (void *)(block_sbrk + 1);
		}
		block_sbrk = expand(size);
		return (void *)(block_sbrk + 1);
	}
	return (void *)(NULL + 1);
}

void os_free(void *ptr)
{
	/* TODO: Implement os_free */
	if (!ptr)
		return;
	struct block_meta *block = (struct block_meta *)ptr - 1;

	if (block->status == STATUS_MAPPED) {
		if (block == block_for_mmap)
			block_for_mmap = block->next;
		else
			block->prev->next = block->next;
			int result = munmap(block, block->size + ALIGN(sizeof(struct block_meta)));

			if (result == -1)
				return;
	} else if (block->status == STATUS_ALLOC) {
		block->status = STATUS_FREE;
		coalesce();
	}
}

void *os_calloc(size_t nmemb, size_t size)
{
	/* TODO: Implement os_calloc */
	if (size <= 0 || nmemb <= 0)
		return NULL;

	size_t dim = size * nmemb;

	dim = ALIGN(dim);

	if (dim + ALIGN(sizeof(struct block_meta)) >= (size_t)getpagesize()) {
		struct block_meta *block_mmap =  (struct block_meta *)mmap(NULL, dim + ALIGN(sizeof(struct block_meta)),
		PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (block_mmap == (void *) -1)
			return NULL;
		block_mmap->size = dim;
		block_mmap->status = STATUS_MAPPED;
		block_mmap->next = block_mmap->prev = NULL;
		if (!block_for_mmap) {
			block_for_mmap = block_mmap;
		} else {
			struct block_meta *iter_mmap = block_for_mmap;

			while (iter_mmap->next)
				iter_mmap = iter_mmap->next;
			block_mmap->prev = iter_mmap;
			iter_mmap->next = block_mmap;
		}
		memset((void *)(block_mmap + 1), 0, dim);
		return (void *)(block_mmap + 1);
	}

	if (cnt_malloc == 0) {
		cnt_malloc = 1;
		struct block_meta *block_sbrk = heap_preallocate(0);

		head = block_sbrk;
		memset((void *)(block_sbrk + 1), 0, dim);
		return (void *)(block_sbrk + 1);
	}

	if (cnt_malloc == 1) {
		struct block_meta *block_sbrk = find_best_block(dim);

		if (block_sbrk) {
			if (block_sbrk->size >= (dim + ALIGN(sizeof(struct block_meta)) + ALIGN(1)))
				split_block(block_sbrk, dim + ALIGN(sizeof(struct block_meta)));
			block_sbrk->status = STATUS_ALLOC;
			memset((void *)(block_sbrk + 1), 0, dim);
			return (void *)(block_sbrk + 1);
		}
		block_sbrk = expand(dim);
		memset((void *) (block_sbrk + 1), 0, dim);
		return (void *)(block_sbrk + 1);
	}
	memset((void *)(NULL + 1), 0, dim);
	return (void *)(NULL + 1);
}

void *os_realloc(void *ptr, size_t size)
{
	/* TODO: Implement os_realloc */
	if (ptr == NULL)
        return os_malloc(size);

    if (size == 0) {
        os_free(ptr);
        return NULL;
    }
    struct block_meta *use_block = (struct block_meta *) (((char *) ptr) - ALIGN(sizeof(struct block_meta)));

    if (use_block->status == STATUS_FREE)
        return NULL;
    if (use_block->size == ALIGN(size))
        return ptr;

    /*
     * Memory allocated with mmap cannot be reused so a new block is needed
     * then copying data and freeing the old one
     */
    if (ALIGN(size) + ALIGN(sizeof(struct block_meta)) >= PRAG_MMAP ||
        use_block->status == STATUS_MAPPED) {
        void *new_block = os_malloc(size);

        memcpy(new_block, ptr, MIN(use_block->size, ALIGN(size)));
        os_free(ptr);
        return new_block;
    }

    /*
     * Memory allocated with sbrk can be reused but memory might need
     * to be expanded. if not, coalesce the blocks and create
     * new blocks to fit the memory
     */
    if (ALIGN(size) + ALIGN(sizeof(struct block_meta)) < PRAG_MMAP) {
        if (ALIGN(size) > use_block->size) {
            struct block_meta *temp_start = head;

            while (temp_start->next != NULL)
                temp_start = temp_start->next;
            if (use_block->next == NULL) {
                void *brk_ptr = (void *) sbrk(ALIGN(size) - temp_start->size);

                DIE(brk_ptr == (void *)-1, "sbrk");
                temp_start->status = STATUS_ALLOC;
                temp_start->size = ALIGN(size);
            }
            while (ALIGN(size) > use_block->size &&
                   use_block->next && use_block->next->status == STATUS_FREE) {
                use_block->size += use_block->next->size + ALIGN(sizeof(struct block_meta));
                if (use_block->next->next) {
                    use_block->next->next->prev = use_block;
                    use_block->next = use_block->next->next;
                } else {
                    use_block->next = NULL;
                }
            }
            if (ALIGN(size) > use_block->size) {
                void *new_block = os_malloc(size);

                memcpy(new_block, ptr, MIN(use_block->size, ALIGN(size)));
                os_free(ptr);
                return new_block;
            }
        }

        if (ALIGN(size) + ALIGN(sizeof(struct block_meta)) + ALIGN(1) <= use_block->size)
            split_block(use_block, ALIGN(size) + ALIGN(sizeof(struct block_meta)));
    }
    return (void *) (use_block + 1);
}
	

