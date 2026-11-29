# Shima QFPROM cell userspace interface

Import the original sm8350 qfprom-sys driver without changing its source.
Source revision and SHA-256 are recorded in source-import.json. Its existing
qcom,qfprom-sys DT node exports named NVMEM cells as read-only binary files.
The separate ACK QFPROM driver remains the actual hardware provider.

Original Renoir libdisplayskuutils reads SoC ID450, then the named fuse files
under /sys/devices/platform/soc/soc:qfprom@0/. Without this bridge, restoring
socinfo exposes an incomplete SKU path: primary display creation fails and
the composer stalls in its failure cleanup. Export real NVMEM data rather
than changing the reported SoC, guessing fuse values or patching the ROM.

Build with tools/build-renoir-qfprom-sys.sh and load after qfprom in first
stage, before vendor display services. All imports use certified core KMI;
the driver adds no exported symbols or core/Image/config changes.
