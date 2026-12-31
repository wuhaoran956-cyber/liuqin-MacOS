/* SPDX-License-Identifier: MIT */
#ifndef GPU_USER_CLIENT_H
#define GPU_USER_CLIENT_H
#include "GpuDevice.h"
class IOService;
class IOUserClient;
class OSDictionary;
class OSObject;
struct GpuWindow;
struct GpuWindowImage;

/* Starts the device with IOKit's side of the services (surfaces, mappings) and lets programs open it through the accelerator, which the
 * caller registers after this. */
IOReturn GpuPublish(GpuDevice *,GpuDeviceConfig,IOService *accelerator);
/* The device once it is published. */
GpuDevice *GpuPublished();
/* IOService::newUserClient of the accelerator, for the connections of GpuOpenType and GpuWindowOpenType. */
IOReturn GpuNewUserClient(IOService *provider,task_t,void *security,uint32_t type,OSDictionary *properties,IOUserClient **);

/* A retained IOSurface that the task may look up, and a send right to one for the task. */
OSObject *GpuSurfaceLookUp(task_t,uint32_t id);
IOReturn GpuSurfacePort(task_t,OSObject *surface,uint32_t *name);

/* GpuWindows.cpp */
bool GpuWindowsStart();
IOReturn GpuNewWindowClient(IOService *provider,task_t,void *security,OSDictionary *properties,IOUserClient **);
IOReturn GpuFindWindow(task_t,GpuWindow *);
IOReturn GpuSetWindowImage(task_t,GpuWindowImage *);
#endif
