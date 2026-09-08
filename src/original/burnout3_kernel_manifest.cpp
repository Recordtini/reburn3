#include "burnout3_kernel_manifest.h"

#include <iomanip>
#include <sstream>

namespace reburn::original {
namespace {

// Slot/ordinal pairs were read, without execution, from the user's retail XBE:
// SHA-256 9f497acd82adb8edfb72cc31aeeb35010b45d32b13a3f1fc6540717ff24d13f9.
// Canonical names and function/data classification were checked against:
// Cxbx-Reloaded-reference @ 585c49a50af1255ab155099e06f24505f9c5a800,
//   src/core/kernel/exports/KernelThunk.cpp (FUNC versus VARIABLE), and the
//   EXPORTNUM declarations in src/core/kernel/common/*.h.
// All 147 names also agree with xboxrecomp-current
// @ 32da23872a552b12b4a932c9d5a6e952bb3f24bb,
//   tools/xbe_parser/xbe_parser.py, KERNEL_EXPORTS.
// These are interface facts, not copied implementation or game instruction bytes.
// In particular, common/ps.h verifies ordinal 255 as PsCreateSystemThreadEx;
// the manifest does not infer that every other function's ABI is implemented.
constexpr std::array<Burnout3KernelImport, kBurnout3KernelImportCount> kImports = {{
  {0x0036B7C0U, 336U, "XcSHAUpdate", KernelExportKind::Function},
  {0x0036B7C4U, 335U, "XcSHAInit", KernelExportKind::Function},
  {0x0036B7C8U, 337U, "XcSHAFinal", KernelExportKind::Function},
  {0x0036B7CCU, 323U, "XboxHDKey", KernelExportKind::Data},
  {0x0036B7D0U, 325U, "XboxSignatureKey", KernelExportKind::Data},
  {0x0036B7D4U, 354U, "XboxAlternateSignatureKeys", KernelExportKind::Data},
  {0x0036B7D8U, 24U, "ExQueryNonVolatileSetting", KernelExportKind::Function},
  {0x0036B7DCU, 128U, "KeQuerySystemTime", KernelExportKind::Function},
  {0x0036B7E0U, 187U, "NtClose", KernelExportKind::Function},
  {0x0036B7E4U, 218U, "NtQueryVolumeInformationFile", KernelExportKind::Function},
  {0x0036B7E8U, 202U, "NtOpenFile", KernelExportKind::Function},
  {0x0036B7ECU, 289U, "RtlInitAnsiString", KernelExportKind::Function},
  {0x0036B7F0U, 236U, "NtWriteFile", KernelExportKind::Function},
  {0x0036B7F4U, 40U, "HalDiskCachePartitionCount", KernelExportKind::Data},
  {0x0036B7F8U, 219U, "NtReadFile", KernelExportKind::Function},
  {0x0036B7FCU, 67U, "IoCreateSymbolicLink", KernelExportKind::Function},
  {0x0036B800U, 215U, "NtQuerySymbolicLinkObject", KernelExportKind::Function},
  {0x0036B804U, 203U, "NtOpenSymbolicLinkObject", KernelExportKind::Function},
  {0x0036B808U, 69U, "IoDeleteSymbolicLink", KernelExportKind::Function},
  {0x0036B80CU, 301U, "RtlNtStatusToDosError", KernelExportKind::Function},
  {0x0036B810U, 200U, "NtFsControlFile", KernelExportKind::Function},
  {0x0036B814U, 166U, "MmAllocateContiguousMemoryEx", KernelExportKind::Function},
  {0x0036B818U, 180U, "MmQueryAllocationSize", KernelExportKind::Function},
  {0x0036B81CU, 182U, "MmSetAddressProtect", KernelExportKind::Function},
  {0x0036B820U, 171U, "MmFreeContiguousMemory", KernelExportKind::Function},
  {0x0036B824U, 179U, "MmQueryAddressProtect", KernelExportKind::Function},
  {0x0036B828U, 356U, "HalBootSMCVideoMode", KernelExportKind::Data},
  {0x0036B82CU, 178U, "MmPersistContiguousMemory", KernelExportKind::Function},
  {0x0036B830U, 165U, "MmAllocateContiguousMemory", KernelExportKind::Function},
  {0x0036B834U, 164U, "LaunchDataPage", KernelExportKind::Data},
  {0x0036B838U, 49U, "HalReturnToFirmware", KernelExportKind::Function},
  {0x0036B83CU, 190U, "NtCreateFile", KernelExportKind::Function},
  {0x0036B840U, 226U, "NtSetInformationFile", KernelExportKind::Function},
  {0x0036B844U, 211U, "NtQueryInformationFile", KernelExportKind::Function},
  {0x0036B848U, 233U, "NtWaitForSingleObject", KernelExportKind::Function},
  {0x0036B84CU, 198U, "NtFlushBuffersFile", KernelExportKind::Function},
  {0x0036B850U, 196U, "NtDeviceIoControlFile", KernelExportKind::Function},
  {0x0036B854U, 250U, "ObfDereferenceObject", KernelExportKind::Function},
  {0x0036B858U, 246U, "ObReferenceObjectByHandle", KernelExportKind::Function},
  {0x0036B85CU, 71U, "IoFileObjectType", KernelExportKind::Data},
  {0x0036B860U, 189U, "NtCreateEvent", KernelExportKind::Function},
  {0x0036B864U, 16U, "ExEventObjectType", KernelExportKind::Data},
  {0x0036B868U, 225U, "NtSetEvent", KernelExportKind::Function},
  {0x0036B86CU, 193U, "NtCreateSemaphore", KernelExportKind::Function},
  {0x0036B870U, 222U, "NtReleaseSemaphore", KernelExportKind::Function},
  {0x0036B874U, 234U, "NtWaitForSingleObjectEx", KernelExportKind::Function},
  {0x0036B878U, 99U, "KeDelayExecutionThread", KernelExportKind::Function},
  {0x0036B87CU, 294U, "RtlLeaveCriticalSection", KernelExportKind::Function},
  {0x0036B880U, 277U, "RtlEnterCriticalSection", KernelExportKind::Function},
  {0x0036B884U, 143U, "KeSetBasePriorityThread", KernelExportKind::Function},
  {0x0036B888U, 259U, "PsThreadObjectType", KernelExportKind::Data},
  {0x0036B88CU, 124U, "KeQueryBasePriorityThread", KernelExportKind::Function},
  {0x0036B890U, 302U, "RtlRaiseException", KernelExportKind::Function},
  {0x0036B894U, 238U, "NtYieldExecution", KernelExportKind::Function},
  {0x0036B898U, 258U, "PsTerminateSystemThread", KernelExportKind::Function},
  {0x0036B89CU, 255U, "PsCreateSystemThreadEx", KernelExportKind::Function},
  {0x0036B8A0U, 197U, "NtDuplicateObject", KernelExportKind::Function},
  {0x0036B8A4U, 210U, "NtQueryFullAttributesFile", KernelExportKind::Function},
  {0x0036B8A8U, 207U, "NtQueryDirectoryFile", KernelExportKind::Function},
  {0x0036B8ACU, 260U, "RtlAnsiStringToUnicodeString", KernelExportKind::Function},
  {0x0036B8B0U, 308U, "RtlUnicodeStringToAnsiString", KernelExportKind::Function},
  {0x0036B8B4U, 161U, "KfLowerIrql", KernelExportKind::Function},
  {0x0036B8B8U, 129U, "KeRaiseIrqlToDpcLevel", KernelExportKind::Function},
  {0x0036B8BCU, 305U, "RtlTimeToTimeFields", KernelExportKind::Function},
  {0x0036B8C0U, 156U, "KeTickCount", KernelExportKind::Data},
  {0x0036B8C4U, 304U, "RtlTimeFieldsToTime", KernelExportKind::Function},
  {0x0036B8C8U, 142U, "KeSaveFloatingPointState", KernelExportKind::Function},
  {0x0036B8CCU, 139U, "KeRestoreFloatingPointState", KernelExportKind::Function},
  {0x0036B8D0U, 322U, "XboxHardwareInfo", KernelExportKind::Data},
  {0x0036B8D4U, 47U, "HalRegisterShutdownNotification", KernelExportKind::Function},
  {0x0036B8D8U, 326U, "XeImageFileName", KernelExportKind::Data},
  {0x0036B8DCU, 113U, "KeInitializeTimerEx", KernelExportKind::Function},
  {0x0036B8E0U, 149U, "KeSetTimer", KernelExportKind::Function},
  {0x0036B8E4U, 97U, "KeCancelTimer", KernelExportKind::Function},
  {0x0036B8E8U, 145U, "KeSetEvent", KernelExportKind::Function},
  {0x0036B8ECU, 159U, "KeWaitForSingleObject", KernelExportKind::Function},
  {0x0036B8F0U, 107U, "KeInitializeDpc", KernelExportKind::Function},
  {0x0036B8F4U, 324U, "XboxKrnlVersion", KernelExportKind::Data},
  {0x0036B8F8U, 279U, "RtlEqualString", KernelExportKind::Function},
  {0x0036B8FCU, 327U, "XeLoadSection", KernelExportKind::Function},
  {0x0036B900U, 328U, "XeUnloadSection", KernelExportKind::Function},
  {0x0036B904U, 199U, "NtFreeVirtualMemory", KernelExportKind::Function},
  {0x0036B908U, 184U, "NtAllocateVirtualMemory", KernelExportKind::Function},
  {0x0036B90CU, 269U, "RtlCompareMemoryUlong", KernelExportKind::Function},
  {0x0036B910U, 291U, "RtlInitializeCriticalSection", KernelExportKind::Function},
  {0x0036B914U, 217U, "NtQueryVirtualMemory", KernelExportKind::Function},
  {0x0036B918U, 360U, "HalInitiateShutdown", KernelExportKind::Function},
  {0x0036B91CU, 357U, "IdexChannelObject", KernelExportKind::Data},
  {0x0036B920U, 340U, "XcHMAC", KernelExportKind::Function},
  {0x0036B924U, 15U, "ExAllocatePoolWithTag", KernelExportKind::Function},
  {0x0036B928U, 17U, "ExFreePool", KernelExportKind::Function},
  {0x0036B92CU, 44U, "HalGetInterruptVector", KernelExportKind::Function},
  {0x0036B930U, 160U, "KfRaiseIrql", KernelExportKind::Function},
  {0x0036B934U, 98U, "KeConnectInterrupt", KernelExportKind::Function},
  {0x0036B938U, 109U, "KeInitializeInterrupt", KernelExportKind::Function},
  {0x0036B93CU, 151U, "KeStallExecutionProcessor", KernelExportKind::Function},
  {0x0036B940U, 173U, "MmGetPhysicalAddress", KernelExportKind::Function},
  {0x0036B944U, 175U, "MmLockUnlockBufferPages", KernelExportKind::Function},
  {0x0036B948U, 119U, "KeInsertQueueDpc", KernelExportKind::Function},
  {0x0036B94CU, 176U, "MmLockUnlockPhysicalPage", KernelExportKind::Function},
  {0x0036B950U, 1U, "AvGetSavedDataAddress", KernelExportKind::Function},
  {0x0036B954U, 2U, "AvSendTVEncoderOption", KernelExportKind::Function},
  {0x0036B958U, 4U, "AvSetSavedDataAddress", KernelExportKind::Function},
  {0x0036B95CU, 3U, "AvSetDisplayMode", KernelExportKind::Function},
  {0x0036B960U, 100U, "KeDisconnectInterrupt", KernelExportKind::Function},
  {0x0036B964U, 46U, "HalReadWritePCISpace", KernelExportKind::Function},
  {0x0036B968U, 168U, "MmClaimGpuInstanceMemory", KernelExportKind::Function},
  {0x0036B96CU, 8U, "DbgPrint", KernelExportKind::Function},
  {0x0036B970U, 23U, "ExQueryPoolBlockSize", KernelExportKind::Function},
  {0x0036B974U, 137U, "KeRemoveQueueDpc", KernelExportKind::Function},
  {0x0036B978U, 153U, "KeSynchronizeExecution", KernelExportKind::Function},
  {0x0036B97CU, 252U, "PhyGetLinkState", KernelExportKind::Function},
  {0x0036B980U, 253U, "PhyInitialize", KernelExportKind::Function},
  {0x0036B984U, 158U, "KeWaitForMultipleObjects", KernelExportKind::Function},
  {0x0036B988U, 349U, "XcBlockCryptCBC", KernelExportKind::Function},
  {0x0036B98CU, 347U, "XcKeyTable", KernelExportKind::Function},
  {0x0036B990U, 346U, "XcDESKeyParity", KernelExportKind::Function},
  {0x0036B994U, 339U, "XcRC4Crypt", KernelExportKind::Function},
  {0x0036B998U, 338U, "XcRC4Key", KernelExportKind::Function},
  {0x0036B99CU, 345U, "XcModExp", KernelExportKind::Function},
  {0x0036B9A0U, 344U, "XcVerifyPKCS1Signature", KernelExportKind::Function},
  {0x0036B9A4U, 195U, "NtDeleteFile", KernelExportKind::Function},
  {0x0036B9A8U, 355U, "XePublicKeyData", KernelExportKind::Data},
  {0x0036B9ACU, 353U, "XboxLANKey", KernelExportKind::Data},
  {0x0036B9B0U, 86U, "IofCallDriver", KernelExportKind::Function},
  {0x0036B9B4U, 62U, "IoBuildSynchronousFsdRequest", KernelExportKind::Function},
  {0x0036B9B8U, 247U, "ObReferenceObjectByName", KernelExportKind::Function},
  {0x0036B9BCU, 150U, "KeSetTimerEx", KernelExportKind::Function},
  {0x0036B9C0U, 126U, "KeQueryPerformanceCounter", KernelExportKind::Function},
  {0x0036B9C4U, 127U, "KeQueryPerformanceFrequency", KernelExportKind::Function},
  {0x0036B9C8U, 42U, "HalDiskSerialNumber", KernelExportKind::Data},
  {0x0036B9CCU, 41U, "HalDiskModelNumber", KernelExportKind::Data},
  {0x0036B9D0U, 181U, "MmQueryStatistics", KernelExportKind::Function},
  {0x0036B9D4U, 228U, "NtSetSystemTime", KernelExportKind::Function},
  {0x0036B9D8U, 170U, "MmDeleteKernelStack", KernelExportKind::Function},
  {0x0036B9DCU, 169U, "MmCreateKernelStack", KernelExportKind::Function},
  {0x0036B9E0U, 312U, "RtlUnwind", KernelExportKind::Function},
  {0x0036B9E4U, 95U, "KeBugCheck", KernelExportKind::Function},
  {0x0036B9E8U, 87U, "IofCompleteRequest", KernelExportKind::Function},
  {0x0036B9ECU, 85U, "IoSynchronousFsdRequest", KernelExportKind::Function},
  {0x0036B9F0U, 84U, "IoSynchronousDeviceIoControlRequest", KernelExportKind::Function},
  {0x0036B9F4U, 65U, "IoCreateDevice", KernelExportKind::Function},
  {0x0036B9F8U, 74U, "IoInvalidDeviceRequest", KernelExportKind::Function},
  {0x0036B9FCU, 83U, "IoStartPacket", KernelExportKind::Function},
  {0x0036BA00U, 81U, "IoStartNextPacket", KernelExportKind::Function},
  {0x0036BA04U, 359U, "IoMarkIrpMustComplete", KernelExportKind::Function},
  {0x0036BA08U, 358U, "HalIsResetOrShutdownPending", KernelExportKind::Function},
}};

std::string HexAddress(std::uint32_t address)
{
  std::ostringstream text;
  text << "0x" << std::hex << std::uppercase << std::setfill('0')
       << std::setw(8) << address;
  return text.str();
}

} // namespace

const std::array<Burnout3KernelImport, kBurnout3KernelImportCount> &
Burnout3KernelImports() noexcept
{
  return kImports;
}

const Burnout3KernelImport *LookupBurnout3KernelImport(
  std::uint32_t ordinal
) noexcept
{
  for (const auto &entry : kImports) {
    if (entry.ordinal == ordinal) {
      return &entry;
    }
  }
  return nullptr;
}

bool ValidateBurnout3KernelImports(const xbe::Image &image, std::string &error)
{
  error.clear();
  if (image.kernelThunkAddress != kBurnout3KernelThunkAddress) {
    error = "Kernel import table starts at " + HexAddress(image.kernelThunkAddress)
      + "; expected " + HexAddress(kBurnout3KernelThunkAddress) + ".";
    return false;
  }
  if (image.kernelImports.size() != kImports.size()) {
    error = "Kernel import count is " + std::to_string(image.kernelImports.size())
      + "; expected " + std::to_string(kImports.size()) + ".";
    return false;
  }
  for (std::size_t index = 0; index < kImports.size(); ++index) {
    const auto &actual = image.kernelImports[index];
    const auto &expected = kImports[index];
    if (actual.thunkAddress != expected.thunkAddress
        || actual.ordinal != expected.ordinal) {
      error = "Kernel import slot " + std::to_string(index) + " is "
        + HexAddress(actual.thunkAddress) + " / ordinal "
        + std::to_string(actual.ordinal) + "; expected "
        + HexAddress(expected.thunkAddress) + " / ordinal "
        + std::to_string(expected.ordinal) + " (" + expected.name + ").";
      return false;
    }
  }
  return true;
}

} // namespace reburn::original
