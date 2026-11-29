# SMEM-backed SoC identification

Driver based on the exact certified ACK source revision recorded in
source-import.json. Retain its Qualcomm/Linux Foundation and Linaro copyright.
The SMEM provider already registers a qcom-socinfo platform device. This module
binds it and publishes the actual firmware SoC ID/version via the standard SoC
bus, including /sys/devices/soc0/soc_id consumed by original Renoir userspace.

Build with tools/build-renoir-socinfo.sh and stage before vendor userspace. The
module imports only certified core KMI and qcom_smem_get from the existing
external SMEM provider; it adds no exports or core configuration/source changes.
Unknown marketing names in the ACK ID table do not change the firmware soc_id.
This is not a hardcoded platform-ID or userspace-property override.

The small legacy attribute group restores `hw_platform`, `platform_version`,
`platform_subtype_id` and `platform_subtype` consumed by the original sensors
registry. Values come from the real, size/version-checked SMEM item137 fields;
platform/subtype string mappings follow the Renoir5.4 driver. The standard
SoC registration API accepts a custom attribute group, and each attribute
owns its immutable value. No private SoC bus structures, non-KMI getter,
global singleton lookup, guessed board ID or userspace property is used.
