/* PS5 Cooling & System Center - Pro: the console's own eject of a USB drive, asked for by the app itself (03.12.2026).
 *
 * A port of ShadowMountPlus src/sm_usb.c (drakmor, 1.7beta12, GPL-3.0; this project is GPL-3.0-or-later): when ShadowMountPlus does not run, the app
 * asks the console the same way ShadowMountPlus does. The request goes over IPMI to the system's automounter (SceAutoMounterIpc in ShellCore, the
 * service behind "remove safely" in the console's own menu): list the USB devices (0x30015), read each one's mount point (0x30013), check that the
 * mount is still the one that was checked before, then the eject (0x30025), once, never repeated, not even after an error. The console then
 * unmounts the drive itself (a forced unmount, firmware analysis of 21.11.2026); usbeject.c waits until the mount is gone.
 *
 * Wire formats and method ids as ShadowMountPlus verified them in ShellCore's dispatch table and libSceUsbStorage on 9.40; the analysis of 21.11.2026
 * found the same interface on 4.00 to 12.70 (the firmware 4.03 of the colleague whose console crashed included).
 *
 * The IPMI part is ShadowMountPlus's code (copyright drakmor), GPL-3.0 as there; changed only in names, the log and the `asked` field. See
 * THIRD_PARTY_NOTICES.md.
 *
 * 04.12.2026, the user's rule: without ShadowMountPlus the app ejects the way ShadowMountPlus does, one to one. Its look at the live volume
 * (sm_usb_check_mount, a statfs of the mount point) is therefore used by usbeject.c as well, where ShadowMountPlus uses it: when the eject is asked for
 * and while it waits for the mount to go. And its stop when the console leaves for rest mode or switches off (the state it reads from the system's
 * event flags, sm_shellcore_flags.c) is read here, once, when the eject is asked for and once more right before the request. */
#include "dynsym.h"
#include "ps5tm.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>

#define USB_DEVICE_LIMIT          8u
#define USB_MOUNT_POINT_SIZE      128u
#define USB_IPMI_MIN_STORAGE_SIZE 0x1000u

typedef struct {
  const void *data;
  size_t      size;
} usb_ipmi_input_t;

/* The client's BufferInfo has the same 24-byte stride as the server's output array; the third field is written by IPMI, also for a single output. */
typedef struct {
  void  *data;
  size_t capacity;
  size_t written;
} usb_ipmi_output_t;

typedef struct {
  void *storage;
  void *client;
} usb_ipmi_client_t;

/* The firmware's C++ ABI, through the SDK's libSceIpmi link stub (the build links -lSceIpmi). */
extern void     usb_ipmi_config_ctor(void *) __asm__("_ZN4IPMI6Client6ConfigC1Ev");
extern uint64_t usb_ipmi_storage_size(void *) __asm__("_ZN4IPMI6Client6Config24estimateClientMemorySizeEv");
extern int      usb_ipmi_create(void **, const void *, void *, void *) __asm__("_ZN4IPMI6Client6createEPPS0_PKNS0_6ConfigEPvS6_");
extern int      usb_ipmi_connect(void *, const void *, size_t, int32_t *) __asm__("_ZN4IPMI4impl10ClientImpl7connectEPKvmPi");
extern int      usb_ipmi_invoke(void *, uint32_t, const usb_ipmi_input_t *, uint32_t, int32_t *, usb_ipmi_output_t *, uint32_t)
                  __asm__("_ZN4IPMI4impl10ClientImpl16invokeSyncMethodEjPKNS_8DataInfoEjPiPNS_10BufferInfoEj");
extern void     usb_ipmi_terminate(void *) __asm__("_ZN4IPMI4impl10ClientImpl19terminateConnectionEv");
extern void     usb_ipmi_destroy(void *) __asm__("_ZN4IPMI4impl10ClientImpl7destroyEv");

/* ClientImpl::destroy is void and can leave a live kid behind on failure. Its kid field (+8) and success sentinel (-1) as ShadowMountPlus verified them
   in libSceIpmi 9.40. */
typedef struct {
  void    *vtable;
  uint32_t kid;
} usb_ipmi_client_header_t;

/* A failed destroy keeps its storage until the app ends: no further eject is asked for then, so that this rare leftover cannot grow. */
static atomic_bool g_cleanup_failed = ATOMIC_VAR_INIT(false);

_Static_assert(sizeof(usb_ipmi_input_t) == 16, "IPMI DataInfo ABI");
_Static_assert(sizeof(usb_ipmi_output_t) == 24, "IPMI BufferInfo ABI");

static int
mount_path_ok(const char *path) {
  return path && (!strcmp(path, "/mnt/ext0") || (strlen(path) == 9 && !strncmp(path, "/mnt/usb", 8) && path[8] >= '0' && path[8] <= '7'));
}

uint64_t
ps5tm_usb_filesystem_id(const struct statfs *mount) {
  uint64_t id;
  _Static_assert(sizeof(mount->f_fsid) == sizeof(id), "filesystem identity ABI");
  memcpy(&id, &mount->f_fsid, sizeof(id));
  return id;
}

/* ShadowMountPlus's sm_usb_check_mount: the mount on `path` is still the one that was checked: same source, same file system id, no nullfs. 0 yes,
   ENOENT not mounted any more (the folder may stay behind on its tmpfs after the unmount), ESTALE another one, else the errno of statfs. */
int
ps5tm_usb_check_mount(const char *path, const char *source, uint64_t mount_id) {
  if(!mount_path_ok(path) || !source || !source[0]) return EINVAL;
  struct statfs cur;
  if(statfs(path, &cur) != 0) return errno ? errno : EIO;
  if(strcmp(cur.f_mntonname, path)) return ENOENT;
  return !strcmp(cur.f_mntfromname, source) && strcmp(cur.f_fstypename, "nullfs") && ps5tm_usb_filesystem_id(&cur) == mount_id ? 0 : ESTALE;
}

/* Is the console leaving: on its way to rest mode, in it, or switching off? ShadowMountPlus keeps a thread on the system's event flags and holds every
   eject back from the moment "SceSystemStateMgrInfo" names SUSPEND_ON_GOING (300), MAIN_ON_STANDBY (500) or SHUTDOWN_ON_GOING (100), or
   "SceSystemStateMgrStatus" carries the bit of a shutdown the system UI has begun (0x200000), until the state is WORKING (1000) again
   (sm_shellcore_flags.c poll_shellcore_flag, main.c runtime_sleep_mode_active). The app has no such thread: it reads the two flags at the moment it needs
   them, the same call (poll, OR over all bits). 1 leaving, 0 not, -1 not to be known (the eject goes on then, as before 04.12.2026; the caller logs it).
   Resolved by name in the kernel library (dynsym.c; ShadowMountPlus links them through a stub of its own): a firmware without these calls answers
   "not to be known". */
#define KERNEL_LIB "libkernel_sys.sprx"
int
ps5tm_usb_console_leaving(void) {
  typedef int (*open_fn)(intptr_t *, const char *);
  typedef int (*poll_fn)(intptr_t, uint64_t, unsigned int, uint64_t *);
  typedef int (*close_fn)(intptr_t);
  open_fn  ef_open  = (open_fn)ps5tm_dynsym(KERNEL_LIB, "sceKernelOpenEventFlag");
  poll_fn  ef_poll  = (poll_fn)ps5tm_dynsym(KERNEL_LIB, "sceKernelPollEventFlag");
  close_fn ef_close = (close_fn)ps5tm_dynsym(KERNEL_LIB, "sceKernelCloseEventFlag");
  if(!ef_open || !ef_poll || !ef_close) return -1;
  int leaving = -1;
  intptr_t ef = -1;
  if(ef_open(&ef, "SceSystemStateMgrInfo") >= 0) {
    uint64_t pattern = 0;
    if(ef_poll(ef, UINT64_MAX, 2u, &pattern) >= 0) {
      const unsigned state = (unsigned)(pattern & 0xFFFFu);
      leaving = state == 100u || state == 300u || state == 500u;
    }
    ef_close(ef);
  }
  if(leaving != 0) return leaving;
  ef = -1;
  if(ef_open(&ef, "SceSystemStateMgrStatus") >= 0) {         /* not a required flag there either: unreadable means "no shutdown begun" */
    uint64_t pattern = 0;
    if(ef_poll(ef, UINT64_MAX, 2u, &pattern) >= 0 && (pattern & 0x0000000000200000ULL)) leaving = 1;
    ef_close(ef);
  }
  return leaving;
}

static int
native_error(int32_t status) {
  if(((uint32_t)status & 0xffff0000u) == 0x80020000u && ((uint32_t)status & 0xffffu)) return (int)((uint32_t)status & 0xffffu);
  return status ? EIO : 0;
}

static void
close_ipmi(usb_ipmi_client_t *ipc) {
  if(ipc->client) {
    /* the connection ends here before destroy: destroy on a connected client returns EBUSY. No round trip to the other side is needed. */
    usb_ipmi_terminate(ipc->client);
    usb_ipmi_destroy(ipc->client);
    uint32_t kid;
    memcpy(&kid, (const char *)ipc->client + offsetof(usb_ipmi_client_header_t, kid), sizeof(kid));
    if(kid != UINT32_MAX) {
      atomic_store_explicit(&g_cleanup_failed, true, memory_order_release);
      PS5TM_WARN("usb_ipmi_cleanup", "Die Verbindung zum Auswerfen der Konsole ließ sich nicht abbauen (kid 0x%08x). Bis zum nächsten Start der App wirft sie ohne "
                 "ShadowMountPlus kein Laufwerk mehr aus.", kid);
      return;                                                  /* the storage stays: the client may still use it */
    }
  }
  free(ipc->storage);
}

static int
open_ipmi(usb_ipmi_client_t *ipc, int32_t *native) {
  memset(ipc, 0, sizeof(*ipc));
  if(atomic_load_explicit(&g_cleanup_failed, memory_order_acquire)) return EIO;
  unsigned char config[0x200] __attribute__((aligned(16))) = { 0 };
  usb_ipmi_config_ctor(config);
  memcpy(config, "SceAutoMounterIpc", sizeof("SceAutoMounterIpc"));   /* the service name has 17 characters, not a 16-byte string */
  uint32_t flag = 1;
  uint64_t request_size = 0x200, response_size = 0xf800;
  memcpy(config + 0x1c, &flag, sizeof(flag));
  memcpy(config + 0x28, &request_size, sizeof(request_size));
  memcpy(config + 0x30, &response_size, sizeof(response_size));
  uint64_t size = usb_ipmi_storage_size(config);
  if(size < USB_IPMI_MIN_STORAGE_SIZE || size > 0x100000u) return ENOTSUP;
  ipc->storage = calloc(1, (size_t)size);
  if(!ipc->storage) return ENOMEM;
  int32_t rc = usb_ipmi_create(&ipc->client, config, NULL, ipc->storage);
  if(rc || !ipc->client) {
    *native = rc;
    ipc->client = NULL;
    return rc ? native_error(rc) : EIO;
  }
  int32_t result = 0;
  rc = usb_ipmi_connect(ipc->client, NULL, 0, &result);
  *native = rc ? rc : result;
  return native_error(*native);
}

static int
invoke_ipmi(usb_ipmi_client_t *ipc, uint32_t method, const usb_ipmi_input_t *input, usb_ipmi_output_t *output, uint32_t output_count, int32_t *native) {
  int32_t result = 0;
  int32_t rc = usb_ipmi_invoke(ipc->client, method, input, input ? 1 : 0, &result, output, output_count);
  *native = rc ? rc : result;
  return native_error(*native);
}

int
ps5tm_usb_ipmi_eject(const char *path, const char *source, uint64_t mount_id, int32_t *native, int *asked) {
  if(!native || !asked) return EINVAL;
  *native = 0;
  *asked = 0;
  if(!mount_path_ok(path) || !source || !source[0]) return EINVAL;

  usb_ipmi_client_t ipc;
  int status = open_ipmi(&ipc, native);
  if(status) goto done;

  uint32_t ids[USB_DEVICE_LIMIT] = { 0 };
  int32_t  count = 0;
  uint64_t capacity = USB_DEVICE_LIMIT;
  usb_ipmi_input_t  input = { &capacity, sizeof(capacity) };
  usb_ipmi_output_t output[] = { { ids, sizeof(ids), 0 }, { &count, sizeof(count), 0 } };
  status = invoke_ipmi(&ipc, 0x30015, &input, output, 2, native);
  if(status) goto done;
  if(count < 0 || count > (int32_t)USB_DEVICE_LIMIT || output[0].written != sizeof(ids) || output[1].written != sizeof(count)) {
    status = EIO;
    goto done;
  }

  status = ENOENT;
  for(int32_t i = 0; i < count; ++i) {
    char mount_point[USB_MOUNT_POINT_SIZE] = { 0 };
    uint32_t args[] = { ids[i], sizeof(mount_point) };
    usb_ipmi_input_t  point_input = { args, sizeof(args) };
    usb_ipmi_output_t point_output = { mount_point, sizeof(mount_point), 0 };
    status = invoke_ipmi(&ipc, 0x30013, &point_input, &point_output, 1, native);
    if(status) goto done;
    if(!memchr(mount_point, '\0', sizeof(mount_point)) || point_output.written != sizeof(mount_point)) {
      status = EIO;
      goto done;
    }
    if(strcmp(path, mount_point)) {
      status = ENOENT;
      continue;
    }
    /* listing and connecting may take time: a drive plugged in meanwhile under the same usbN/daN names must not get the eject meant for the old one */
    status = ps5tm_usb_check_mount(path, source, mount_id);
    if(status) goto done;
    usb_ipmi_input_t eject_input = { &ids[i], sizeof(ids[i]) };
    *asked = 1;                                                /* from here the console may cut the drive off */
    status = invoke_ipmi(&ipc, 0x30025, &eject_input, NULL, 0, native);
    goto done;                                                 /* never asked twice, not even after an error */
  }

done:
  close_ipmi(&ipc);
  if(*asked) PS5TM_INFO("usb_ipmi_eject", "%s: Die Konsole wurde gebeten, das Laufwerk auszuwerfen (Ergebnis %d, Status der Konsole 0x%08x).", path, status, (unsigned)*native);
  else PS5TM_INFO("usb_ipmi_eject", "%s: Die Konsole wurde nicht gebeten auszuwerfen (Ergebnis %d, Status der Konsole 0x%08x).", path, status, (unsigned)*native);
  return status;
}
