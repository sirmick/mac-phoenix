/*****************************************************************************
 *                                                                           *
 *                                   PPC.h                                   *
 *                                   =====                                   *
 *                                                                           *
 * Needs:                                                                    *
 *     MacTypes.h    Str32, ScriptCode, OSType, Boolean, Ptr, OSErr,         *
 *                   StringPtr, Size                                         *
 *                                                                           *
 *                                                                           *
 *****************************************************************************/


#pragma once
#include "base/mactype.h"
#include <cassert>
#include <iosfwd>
#include <base/lowglobals.h>
#include "ExMacTypes.h"

#define MODULE_NAME PPC
#include <base/api-module.h>


namespace Executor {

typedef int16_t PPCPortKinds;

typedef int16_t PPCLocationKind;

struct EntityName{GUEST_STRUCT;GUEST<Str32> objStr;GUEST<Str32> typeStr;GUEST<Str32> zoneStr;};void describeStruct(const EntityName&, std::ostream&);

struct PPCXTIAddress{GUEST_STRUCT;GUEST<int16_t> fAddressType;uint8_t fAddress[96];};void describeStruct(const PPCXTIAddress&, std::ostream&);

struct PPCAddrRec{GUEST_STRUCT;uint8_t Reserved[3];uint8_t xtiAddrLen;PPCXTIAddress xtiAddr;};void describeStruct(const PPCAddrRec&, std::ostream&);

struct LocationNameRec{GUEST_STRUCT;GUEST<PPCLocationKind> locationKindSelector;union{EntityName npbEntity;GUEST<Str32> npbType;PPCAddrRec xtiType;} u;};static_assert(sizeof(LocationNameRec) == 104);void describeStruct(const LocationNameRec&, std::ostream&);

struct PPCPortRec{GUEST_STRUCT;GUEST<ScriptCode> nameScript;GUEST<Str32> name;GUEST<PPCPortKinds> portKindsSelector;union{GUEST<Str32> portTypeStr;struct{GUEST<OSType> creator;GUEST<OSType> type;} port;} u;};static_assert(sizeof(PPCPortRec) == 72);void describeStruct(const PPCPortRec&, std::ostream&);

typedef PPCPortRec *PPCPortPtr;

enum {ppcServiceRealTime = 1,
ppcNoLocation = 0,
ppcNBPLocation = 1,
ppcNBPTypeLocation = 2,
ppcXTIAddrLocation = 3,
ppcByCreatorAndType = 1,
ppcByString = 2,
ppcLocalOrigin = 1,
ppcRemoteOrigin = 2,
notInitErr = -900,
nameTypeErr = -902,
noPortErr = -903,
noGlobalsErr = -904,
localOnlyErr = -905,
destPortErr = -906,
sessTableErr = -907,
noSessionErr = -908,
badReqErr = -909,
portNameExistsErr = -910,
noUserNameErr = -911,
userRejectErr = -912,
noMachineNameErr = -913,
noToolboxNameErr = -914,
noResponseErr = -915,
portClosedErr = -916,
sessClosedErr = -917,
badPortNameErr = -919,
noDefaultUserErr = -922,
notLoggedInErr = -923,
noUserRefErr = -924,
networkErr = -925,
noInformErr = -926,
authFailErr = -927,
noUserRecErr = -928,
badServiceMethodErr = -930,
badLocNameErr = -931,
};

typedef uint8_t PPCServiceType;

typedef int8_t PPCSessionOrigin;

typedef int16_t PPCPortRefNum;

typedef int32_t PPCSessRefNum;

typedef LocationNameRec *LocationNamePtr;

struct PortInfoRec{GUEST_STRUCT;int8_t filler1;Boolean authRequired;PPCPortRec name;};static_assert(sizeof(PortInfoRec) == 74);void describeStruct(const PortInfoRec&, std::ostream&);

typedef PortInfoRec *PortInfoPtr;

typedef PortInfoRec *PortInfoArrayPtr;

union PPCParamBlockRec;

typedef PPCParamBlockRec *PPCParamBlockPtr;

using PPCCompUPP = UPP<void(PPCParamBlockPtr pb)>;


struct PPCOpenPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<PPCPortRefNum> portRefNum;GUEST<int32_t> filler1;PPCServiceType serviceType;uint8_t resFlag;GUEST<PPCPortPtr> portName;GUEST<LocationNamePtr> locationName;Boolean networkVisible;Boolean nbpRegistered;};void describeStruct(const PPCOpenPBRec&, std::ostream&);

typedef PPCOpenPBRec *PPCOpenPBPtr;

struct PPCInformPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<PPCPortRefNum> portRefNum;GUEST<PPCSessRefNum> sessRefNum;PPCServiceType serviceType;Boolean autoAccept;GUEST<PPCPortPtr> portName;GUEST<LocationNamePtr> locationName;GUEST<StringPtr> userName;GUEST<uint32_t> userData;PPCSessionOrigin requestType;int8_t filler;};void describeStruct(const PPCInformPBRec&, std::ostream&);

typedef PPCInformPBRec *PPCInformPBPtr;

struct PPCStartPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<PPCPortRefNum> portRefNum;GUEST<PPCSessRefNum> sessRefNum;PPCServiceType serviceType;uint8_t resFlag;GUEST<PPCPortPtr> portName;GUEST<LocationNamePtr> locationName;GUEST<uint32_t> rejectInfo;GUEST<uint32_t> userData;GUEST<uint32_t> userRefNum;};void describeStruct(const PPCStartPBRec&, std::ostream&);

typedef PPCStartPBRec *PPCStartPBPtr;

struct PPCAcceptPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<PPCSessRefNum> sessRefNum;};void describeStruct(const PPCAcceptPBRec&, std::ostream&);

typedef PPCAcceptPBRec *PPCAcceptPBPtr;

struct PPCRejectPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<PPCSessRefNum> sessRefNum;GUEST<int16_t> filler2;GUEST<int32_t> filler3;GUEST<int32_t> filler4;GUEST<uint32_t> rejectInfo;};void describeStruct(const PPCRejectPBRec&, std::ostream&);

typedef PPCRejectPBRec *PPCRejectPBPtr;

struct PPCWritePBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<PPCSessRefNum> sessRefNum;GUEST<Size> bufferLength;GUEST<Size> actualLength;GUEST<Ptr> bufferPtr;Boolean more;int8_t filler2;GUEST<uint32_t> userData;GUEST<OSType> blockCreator;GUEST<OSType> blockType;};void describeStruct(const PPCWritePBRec&, std::ostream&);

typedef PPCWritePBRec *PPCWritePBPtr;

struct PPCReadPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<PPCSessRefNum> sessRefNum;GUEST<Size> bufferLength;GUEST<Size> actualLength;GUEST<Ptr> bufferPtr;Boolean more;int8_t filler2;GUEST<uint32_t> userData;GUEST<OSType> blockCreator;GUEST<OSType> blockType;};void describeStruct(const PPCReadPBRec&, std::ostream&);

typedef PPCReadPBRec *PPCReadPBPtr;

struct PPCEndPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<PPCSessRefNum> sessRefNum;};void describeStruct(const PPCEndPBRec&, std::ostream&);

typedef PPCEndPBRec *PPCEndPBPtr;

struct PPCClosePBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<PPCPortRefNum> portRefNum;};void describeStruct(const PPCClosePBRec&, std::ostream&);

typedef PPCClosePBRec *PPCClosePBPtr;

struct IPCListPortsPBRec{GUEST_STRUCT;GUEST<Ptr> qLink;GUEST<uint16_t> csCode;GUEST<uint16_t> intUse;GUEST<Ptr> intUsePtr;GUEST<PPCCompUPP> ioCompletion;GUEST<OSErr> ioResult;GUEST<uint32_t> Reserved[5];GUEST<int16_t> filler1;GUEST<uint16_t> startIndex;GUEST<uint16_t> requestCount;GUEST<uint16_t> actualCount;GUEST<PPCPortPtr> portName;GUEST<LocationNamePtr> locationName;GUEST<PortInfoArrayPtr> bufferPtr;};void describeStruct(const IPCListPortsPBRec&, std::ostream&);

typedef IPCListPortsPBRec *IPCListPortsPBPtr;

union PPCParamBlockRec{GUEST_STRUCT;PPCOpenPBRec openParam;PPCInformPBRec informParam;PPCStartPBRec startParam;PPCAcceptPBRec acceptParam;PPCRejectPBRec rejectParam;PPCWritePBRec writeParam;PPCReadPBRec readParam;PPCEndPBRec endParam;PPCClosePBRec closeParam;IPCListPortsPBRec listPortsParam;};void describeStruct(const PPCParamBlockRec&, std::ostream&);

// The PPC Toolbox: moveq #selector, D0; _PPC (bit 10: asynchronous).
DISPATCHER_TRAP(PPCDispatch, 0xA0DD, D0W);


OSErr PPCInit();REGISTER_SUBTRAP2(PPCInit, 0xA0DD, 0x0000, PPCDispatch, D0());
LIBRARY_ALSO(InterfaceLib, PPCInit, InterfaceLib);


OSErr PPCOpen(PPCOpenPBPtr pb, Boolean async);FILE_SUBTRAP(PPCOpen, PPCOpenPBPtr, 0xA0DD, 0x0001, PPCDispatch);

OSErr PPCStart(PPCStartPBPtr pb, Boolean async);FILE_SUBTRAP(PPCStart, PPCStartPBPtr, 0xA0DD, 0x0002, PPCDispatch);

OSErr PPCInform(PPCInformPBPtr pb, Boolean async);FILE_SUBTRAP(PPCInform, PPCInformPBPtr, 0xA0DD, 0x0003, PPCDispatch);

OSErr PPCAccept(PPCAcceptPBPtr pb, Boolean async);FILE_SUBTRAP(PPCAccept, PPCAcceptPBPtr, 0xA0DD, 0x0004, PPCDispatch);

OSErr PPCReject(PPCRejectPBPtr pb, Boolean async);FILE_SUBTRAP(PPCReject, PPCRejectPBPtr, 0xA0DD, 0x0005, PPCDispatch);

OSErr PPCWrite(PPCWritePBPtr pb, Boolean async);FILE_SUBTRAP(PPCWrite, PPCWritePBPtr, 0xA0DD, 0x0006, PPCDispatch);

OSErr PPCRead(PPCReadPBPtr pb, Boolean async);FILE_SUBTRAP(PPCRead, PPCReadPBPtr, 0xA0DD, 0x0007, PPCDispatch);

OSErr PPCEnd(PPCEndPBPtr pb, Boolean async);FILE_SUBTRAP(PPCEnd, PPCEndPBPtr, 0xA0DD, 0x0008, PPCDispatch);

OSErr PPCClose(PPCClosePBPtr pb, Boolean async);FILE_SUBTRAP(PPCClose, PPCClosePBPtr, 0xA0DD, 0x0009, PPCDispatch);

OSErr IPCListPorts(IPCListPortsPBPtr pb, Boolean async);FILE_SUBTRAP(IPCListPorts, IPCListPortsPBPtr, 0xA0DD, 0x000A, PPCDispatch);

OSErr IPCKillListPorts(IPCListPortsPBPtr pb);REGISTER_SUBTRAP2(IPCKillListPorts, 0xA0DD, 0x000B, PPCDispatch, D0(A0));
LIBRARY_ALSO(InterfaceLib, IPCKillListPorts, InterfaceLib);


OSErr PPCGetDefaultUser(Ptr args);REGISTER_SUBTRAP2_UNEXPORTED(PPCGetDefaultUser, 0xA0DD, 0x000D, PPCDispatch, D0(A0));


} /* namespace Executor */