#include "statefile_wrapper.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define STATE_SLOTS 10
#define REWIND_SLOT_FIRST 4

typedef struct {
  unsigned char *data;
  size_t size;
  size_t capacity;
  int valid;
} MemSlot;

typedef struct {
  int is_memory;
  int slot;
  size_t pos;
  int can_read;
  int can_write;
  FILE *disk_file;
} StateFileHandle;

static MemSlot s_MemSlots[STATE_SLOTS];
static int s_RewindMemoryMode = 0;

static int extract_slot_from_path(const char *pathname) {
  if (pathname == NULL) return -1;
  const char *dot = strrchr(pathname, '.');
  if (dot == NULL) return -1;
  if (dot[0] != '.' || dot[1] != 's' || dot[2] != 's') return -1;
  if (!isdigit((unsigned char)dot[3]) || dot[4] != '\0') return -1;
  return dot[3] - '0';
}

static int is_rewind_slot(int slot) {
  return slot >= REWIND_SLOT_FIRST && slot < STATE_SLOTS;
}

void statefile_set_rewind_mode(int enabled) {
  s_RewindMemoryMode = enabled ? 1 : 0;
}

static int ensure_slot_capacity(MemSlot *slot, size_t required) {
  if (required <= slot->capacity) return 0;
  size_t new_cap = slot->capacity ? slot->capacity : 4096;
  while (new_cap < required) {
    new_cap <<= 1;
  }
  unsigned char *new_data = (unsigned char *)realloc(slot->data, new_cap);
  if (new_data == NULL) return -1;
  slot->data = new_data;
  slot->capacity = new_cap;
  return 0;
}

FILE * statefile_fopen(const char *pathname, const char *mode) {
  StateFileHandle *h = (StateFileHandle *)malloc(sizeof(StateFileHandle));
  if (h == NULL) return NULL;
  memset(h, 0, sizeof(*h));

  h->can_read = (strchr(mode, 'r') != NULL);
  h->can_write = (strchr(mode, 'w') != NULL);

  int slot = extract_slot_from_path(pathname);
  if (s_RewindMemoryMode && is_rewind_slot(slot)) {
    h->is_memory = 1;
    h->slot = slot;
    h->pos = 0;

    MemSlot *mem = &s_MemSlots[slot];
    if (h->can_write) {
      mem->size = 0;
      mem->valid = 1;
    } else if (h->can_read) {
      if (!mem->valid) {
        free(h);
        return NULL;
      }
    }
    return (FILE *)h;
  }

  h->disk_file = fopen(pathname, mode);
  if (h->disk_file == NULL) {
    free(h);
    return NULL;
  }
  return (FILE *)h;
}

int statefile_fclose(FILE *stream) {
  if (stream == NULL) return -1;
  StateFileHandle *h = (StateFileHandle *)stream;
  int ret = 0;
  if (!h->is_memory && h->disk_file != NULL) {
    ret = fclose(h->disk_file);
  }
  free(h);
  return ret;
}

size_t statefile_fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
  if (stream == NULL || ptr == NULL || size == 0 || nmemb == 0) return 0;
  StateFileHandle *h = (StateFileHandle *)stream;
  if (!h->is_memory) {
    return fread(ptr, size, nmemb, h->disk_file);
  }

  MemSlot *mem = &s_MemSlots[h->slot];
  if (!mem->valid || h->pos >= mem->size) return 0;

  size_t bytes_req = size * nmemb;
  size_t bytes_avail = mem->size - h->pos;
  size_t bytes_read = (bytes_req < bytes_avail) ? bytes_req : bytes_avail;
  memcpy(ptr, mem->data + h->pos, bytes_read);
  h->pos += bytes_read;
  return bytes_read / size;
}

size_t statefile_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
  if (stream == NULL || ptr == NULL || size == 0 || nmemb == 0) return 0;
  StateFileHandle *h = (StateFileHandle *)stream;
  if (!h->is_memory) {
    return fwrite(ptr, size, nmemb, h->disk_file);
  }

  MemSlot *mem = &s_MemSlots[h->slot];
  size_t bytes_req = size * nmemb;
  size_t end_pos = h->pos + bytes_req;

  if (ensure_slot_capacity(mem, end_pos) != 0) {
    return 0;
  }

  if (h->pos > mem->size) {
    memset(mem->data + mem->size, 0, h->pos - mem->size);
  }

  memcpy(mem->data + h->pos, ptr, bytes_req);
  h->pos = end_pos;
  if (end_pos > mem->size) mem->size = end_pos;
  mem->valid = 1;
  return nmemb;
}

int statefile_fseek(FILE *stream, long offset, int whence) {
  if (stream == NULL) return -1;
  StateFileHandle *h = (StateFileHandle *)stream;
  if (!h->is_memory) {
    return fseek(h->disk_file, offset, whence);
  }

  MemSlot *mem = &s_MemSlots[h->slot];
  long long base = 0;
  if (whence == SEEK_SET) {
    base = 0;
  } else if (whence == SEEK_CUR) {
    base = (long long)h->pos;
  } else if (whence == SEEK_END) {
    base = (long long)mem->size;
  } else {
    return -1;
  }

  long long target = base + (long long)offset;
  if (target < 0) return -1;
  h->pos = (size_t)target;
  return 0;
}
