#pragma once
// seed: rollback for OS updates. A new image installed by OTA boots "pending
// verify"; the bootloader returns to the previous image if it reboots before
// confirm() marks it valid. Arduino would mark it valid at the start of boot.
namespace otahealth {
// Marks the running image valid if it is still pending (once per boot).
void confirm(const char* why);
// From loop(): confirms after the image has run for a while.
void tick();
}  // namespace otahealth
