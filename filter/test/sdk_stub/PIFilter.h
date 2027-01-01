// STAND-IN for Adobe's SDK headers, used ONLY by test/fake_host.cpp.
// Hand-written from the documented names the plug-in uses. Field order does not
// match Photoshop: never build the shipping plug-in against this.
#pragma once
#include <windows.h>
#include <cstdint>
typedef int16_t int16; typedef int32_t int32; typedef int16 OSErr;
typedef char* Ptr; typedef Ptr* Handle; typedef unsigned char Str255[256];
typedef uint32_t DescriptorKeyID, DescriptorTypeID;
typedef DescriptorKeyID DescriptorKeyIDArray[];
struct VPoint { int32 v, h; };
struct VRect { int32 top, left, bottom, right; };
struct PlatformData { intptr_t hwnd; };
struct BigDocumentStruct { unsigned char PluginUsing32BitCoordinates; VPoint imageSize32; VRect filterRect32, inRect32, outRect32, maskRect32; };
struct HandleProcs { Handle (*newProc)(int32); void (*disposeProc)(Handle); int32 (*getSizeProc)(Handle); Ptr (*lockProc)(Handle, unsigned char); void (*unlockProc)(Handle); };
typedef struct Opaque1* PIReadDescriptor; typedef struct Opaque2* PIWriteDescriptor; typedef Handle PIDescriptorHandle;
struct ReadDescriptorProcs { PIReadDescriptor (*openReadDescriptorProc)(PIDescriptorHandle, DescriptorKeyIDArray); OSErr (*closeReadDescriptorProc)(PIReadDescriptor); unsigned char (*getKeyProc)(PIReadDescriptor, DescriptorKeyID*, DescriptorTypeID*, int32*); OSErr (*getIntegerProc)(PIReadDescriptor, int32*); OSErr (*getFloatProc)(PIReadDescriptor, double*); };
struct WriteDescriptorProcs { PIWriteDescriptor (*openWriteDescriptorProc)(); OSErr (*closeWriteDescriptorProc)(PIWriteDescriptor, PIDescriptorHandle*); OSErr (*putIntegerProc)(PIWriteDescriptor, DescriptorKeyID, int32); OSErr (*putFloatProc)(PIWriteDescriptor, DescriptorKeyID, const double*); };
struct PIDescriptorParameters { int16 playInfo, recordInfo; PIDescriptorHandle descriptor; WriteDescriptorProcs* writeDescriptorProcs; ReadDescriptorProcs* readDescriptorProcs; };
enum { plugInDialogOptional, plugInDialogRequired, plugInDialogNone };
enum { plugInDialogDontDisplay, plugInDialogDisplay, plugInDialogSilent };
struct FilterRecord {
  unsigned char (*abortProc)(); void (*progressProc)(int32, int32); Handle parameters; int16 planes;
  int16 inLoPlane, inHiPlane, outLoPlane, outHiPlane; void *inData, *outData; int32 inRowBytes, outRowBytes;
  void* platformData; HandleProcs* handleProcs; int16 inLayerPlanes, inTransparencyMask, outLayerPlanes, outTransparencyMask;
  PIDescriptorParameters* descriptorParameters; Str255* errorString; int32 depth; BigDocumentStruct* bigDocumentData; OSErr (*advanceState)();
};
typedef FilterRecord* FilterRecordPtr;
struct AboutRecord { void* platformData; }; typedef AboutRecord* AboutRecordPtr;
enum { filterSelectorAbout, filterSelectorParameters, filterSelectorPrepare, filterSelectorStart, filterSelectorContinue, filterSelectorFinish };
enum { noErr = 0, userCanceledErr = -128, memFullErr = -108, filterBadParameters = -30100, errPlugInHostInsufficient = -30900, errReportString = -30902 };
