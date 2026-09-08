#include "burnout3_kernel_manifest.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <set>
#include <string>

namespace {

int failures = 0;

void Check(bool condition, const char *message)
{
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
  }
}

reburn::xbe::Image MakeImportMetadata()
{
  reburn::xbe::Image image;
  image.kernelThunkAddress = reburn::original::kBurnout3KernelThunkAddress;
  for (const auto &entry : reburn::original::Burnout3KernelImports()) {
    image.kernelImports.push_back({entry.thunkAddress, entry.ordinal});
  }
  return image;
}

void TestCanonicalIdentity()
{
  using namespace reburn::original;
  const auto &imports = Burnout3KernelImports();
  Check(imports.size() == 147, "exact-title import count");
  std::set<std::uint32_t> ordinals;
  std::size_t dataCount = 0;
  for (std::size_t index = 0; index < imports.size(); ++index) {
    const auto &entry = imports[index];
    Check(entry.thunkAddress == 0x0036B7C0U + index * 4U, "contiguous 32-bit slots");
    Check(ordinals.insert(entry.ordinal).second, "no duplicate ordinal");
    Check(entry.name && entry.name[0] != '\0', "canonical name is present");
    Check(LookupBurnout3KernelImport(entry.ordinal) == &entry, "lookup returns manifest entry");
    dataCount += entry.kind == KernelExportKind::Data ? 1U : 0U;
  }
  Check(dataCount == 18, "18 imports are data, not callable function stubs");
  Check(LookupBurnout3KernelImport(0) == nullptr, "ordinal zero is not an export");
  Check(LookupBurnout3KernelImport(254) == nullptr, "valid kernel function absent from title is rejected");
  Check(LookupBurnout3KernelImport(std::numeric_limits<std::uint32_t>::max()) == nullptr,
        "out of range ordinal is rejected");

  struct KnownExport {
    std::uint32_t ordinal;
    std::uint32_t address;
    const char *name;
    KernelExportKind kind;
  };
  // Independently pinned ABI identity checks catch shifted old ordinal tables
  // and the tempting but incorrect classification of XcKeyTable as data.
  constexpr KnownExport known[] = {
    {255, 0x0036B89C, "PsCreateSystemThreadEx", KernelExportKind::Function},
    {190, 0x0036B83C, "NtCreateFile", KernelExportKind::Function},
    {187, 0x0036B7E0, "NtClose", KernelExportKind::Function},
    {347, 0x0036B98C, "XcKeyTable", KernelExportKind::Function},
    {16, 0x0036B864, "ExEventObjectType", KernelExportKind::Data},
    {40, 0x0036B7F4, "HalDiskCachePartitionCount", KernelExportKind::Data},
    {41, 0x0036B9CC, "HalDiskModelNumber", KernelExportKind::Data},
    {42, 0x0036B9C8, "HalDiskSerialNumber", KernelExportKind::Data},
    {71, 0x0036B85C, "IoFileObjectType", KernelExportKind::Data},
    {156, 0x0036B8C0, "KeTickCount", KernelExportKind::Data},
    {164, 0x0036B834, "LaunchDataPage", KernelExportKind::Data},
    {259, 0x0036B888, "PsThreadObjectType", KernelExportKind::Data},
    {322, 0x0036B8D0, "XboxHardwareInfo", KernelExportKind::Data},
    {323, 0x0036B7CC, "XboxHDKey", KernelExportKind::Data},
    {324, 0x0036B8F4, "XboxKrnlVersion", KernelExportKind::Data},
    {325, 0x0036B7D0, "XboxSignatureKey", KernelExportKind::Data},
    {326, 0x0036B8D8, "XeImageFileName", KernelExportKind::Data},
    {353, 0x0036B9AC, "XboxLANKey", KernelExportKind::Data},
    {354, 0x0036B7D4, "XboxAlternateSignatureKeys", KernelExportKind::Data},
    {355, 0x0036B9A8, "XePublicKeyData", KernelExportKind::Data},
    {356, 0x0036B828, "HalBootSMCVideoMode", KernelExportKind::Data},
    {357, 0x0036B91C, "IdexChannelObject", KernelExportKind::Data},
  };
  for (const auto &expected : known) {
    const auto *entry = LookupBurnout3KernelImport(expected.ordinal);
    Check(entry != nullptr, "known export is imported");
    if (entry) {
      Check(entry->thunkAddress == expected.address, "known export uses exact original slot");
      Check(std::string(entry->name) == expected.name, "known export has canonical name");
      Check(entry->kind == expected.kind, "known export has correct function/data kind");
    }
  }
}

void TestStrictImportValidation()
{
  using namespace reburn::original;
  const auto original = MakeImportMetadata();
  auto changed = original;
  std::string error = "stale error";
  Check(ValidateBurnout3KernelImports(original, error), "exact import metadata accepted");
  Check(error.empty(), "success clears diagnostic");

  changed.kernelThunkAddress += 4;
  Check(!ValidateBurnout3KernelImports(changed, error), "relocated table rejected");
  Check(!error.empty(), "failure explains mismatch");
  changed = original;
  changed.kernelImports.pop_back();
  Check(!ValidateBurnout3KernelImports(changed, error), "missing final import rejected");
  changed = original;
  changed.kernelImports.push_back({0x0036BA0C, 254});
  Check(!ValidateBurnout3KernelImports(changed, error), "extra import rejected");
  changed = original;
  changed.kernelImports.clear();
  Check(!ValidateBurnout3KernelImports(changed, error), "empty table rejected");
  changed = original;
  changed.kernelImports[55].ordinal = 254;
  Check(!ValidateBurnout3KernelImports(changed, error), "shifted bootstrap ordinal rejected");
  Check(error.find("PsCreateSystemThreadEx") != std::string::npos,
        "diagnostic identifies expected bootstrap export");
  changed = original;
  std::swap(changed.kernelImports[0].ordinal, changed.kernelImports[1].ordinal);
  Check(!ValidateBurnout3KernelImports(changed, error), "same ordinal set at wrong slots rejected");
  changed = original;
  std::swap(changed.kernelImports.front(), changed.kernelImports.back());
  Check(!ValidateBurnout3KernelImports(changed, error), "reordered metadata rejected");
  changed = original;
  changed.kernelImports[4] = changed.kernelImports[3];
  Check(!ValidateBurnout3KernelImports(changed, error), "duplicated slot rejected");
  changed = original;
  changed.kernelImports.back().thunkAddress += 1;
  Check(!ValidateBurnout3KernelImports(changed, error), "unaligned final slot rejected");
  changed = original;
  changed.kernelImports[0].ordinal |= 0x80000000U;
  Check(!ValidateBurnout3KernelImports(changed, error), "encoded marker cannot masquerade as decoded ordinal");
}

} // namespace

int main()
{
  TestCanonicalIdentity();
  TestStrictImportValidation();
  if (failures == 0) {
    std::cout << "Burnout 3 canonical kernel manifest tests passed.\n";
  }
  return failures == 0 ? 0 : 1;
}
