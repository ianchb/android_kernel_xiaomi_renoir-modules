# Renoir HV/PBS provenance

The hardware reference is SM8350 endpoint
`2c0d4b8372fd7d9648f2ff140130387efe200b0f`.

- Original HV introduction `333712430b0e6bb4048251df2b804fc7077d1357` metadata is retained by the context
  import; inspect its full source SHA in that commit's message.
- Source `cf1e9cc7998afd96d6c95d952cd550129687af24` is preserved as one whole
  Xiaomi HV change. Its two Renoir product defines are selected locally by
  external Kbuild; Haydn/Vili overrides are not selected.
- PBS comes from the same pinned source tree, including the single-event API.
  Its original introduction metadata and final-source provenance are recorded
  in the PBS import commit.

The native companion handles 5.15 debugfs types and diagnostics, genuine
regmap failures, early initialization, managed PBS-node ownership and ordered
input/IRQ/timer teardown. Power-enable and voltage votes are tracked separately
so a failed release can be retried without disabling an unowned vote. PBS
completion detects the real final ACK and timeout and preserves primary
transaction failures when cleanup also fails. Static platform providers remain
resident. Hardware register tables, playback/FIFO behavior and custom FF ABI
remain from the selected original implementation.

See docs/haptics-typec-audit.md in the workspace root and the
reproducible audit/test tools there. Build/DT checks do not establish runtime.

## HV source ancestry through the pinned endpoint

```text
333712430b0e6bb4048251df2b804fc7077d1357 input: misc: Add initial driver to support QTI HV haptics
003090a7a07a4d72c9bac200c8977c90a0393e9b input: qti-hv-haptics: Add debugfs parameters to configure effects
885fb73a42a6bc5f1a133604ad312ed056a3754f input: qcom-hv-haptics: correct pattern source checking logic
3d58be7e94f927921b93a7069b1f678f5528ee6c input: qcom-hv-haptics: ignore parsing non-effect subnodes
2c5524cf8928a8ddacf2d3cad7e5d9ecd272f1fe input: qcom-hv-haptics: Add a regulator device to control SWR slave
43e9761748b2e50ca135afd74b7b5fdb803adcd1 input: misc: qcom-hv-haptics: Add support for V2 HW module
afe365c9f2baf7704a438358b55fac0798060d16 input: qcom-hv-haptics: Add a property to specify FIFO empty threshold
d79818afa606cfad75eb505c2be7c97e86dbf8d2 input: qcom-hv-haptics: update FIFO samples in IRQ thread
87b61856dbdd1d76b028fd46f11d359e28761141 input: qcom-hv-haptics: limit play rate for PM8350B v1 hardware
d9c3ff41747630c9617659cccad7f5957bd25bb0 input: qcom-hv-haptics: store closed-loop brake settings into SDAM
4d50efee0b498349f2301c8e75a7eb6d0796952a input: misc: qcom-hv-haptics: Add support to play custom waveform
b789e7bf6e2d223d8cfd371be2c596e4a01cdd78 input: qcom-hv-haptics: add RC clock calibration for FIFO mode
9a5ca1eeec898b1a1cecff24f2ea2b4da27e20ea Merge "input: qcom-hv-haptics: add RC clock calibration for FIFO mode"
a7b2b418ea7286204b8212276756afc0233bd878 input: misc: qcom-hv-haptics: check nvmem before using it
ec870b7d84e0cfbd3a91911f9499147b03b2fbd3 input: qcom-hv-haptics: set auto resonance when loading effects
3b4dcbd4ef0fea4df7b42d25013ec9ceeb8e395b Merge "input: qcom-hv-haptics: set auto resonance when loading effects"
9837851fd1cacf115393b53e2cdf5125ca68cf1b input: qcom-hv-haptics: Add LRA frequency calibration interfaces
095f8ed8600e546f9cd878111fd52f17ce40edf8 input: qcom-hv-haptics: Add debugfs files for more brake settings
7ca15a569ec496d9845f2c6f86cdbb9f24665670 input: qcom-hv-haptics: check FIFO fill status before stopping play
6caf52bf7a114e3db96d3a8e2d3000d60b4159d8 input: qcom-hv-haptics: adjust T_LRA for auto RC CLK calibration case
e3ff6ae4a03c22cf80f280d8d1c26851f7cc5b09 input: qcom-hv-haptics: detect 5V variant and update gain setting
327de868221594e05ee7df863562a592bbf913ee input: qcom-hv-haptics: update drive waveform data format
88fc3718dbad120668311f790c83a90b21f46e49 input: qcom-hv-haptics: Deglitch fifo-empty interrupt
7f9efca481a78bf9e5ef58bcd70f9f9c8875e837 input: qcom-hv-haptics: restore RC calibration mode after FIFO playing
49ed411fac6475ffc34bdce69bd3409822365662 input: qcom-hv-haptics: Fix a possible NULL pointer dereference
0ea391bae1d9b39e2448428e444a554609f9a7ae Merge "input: qcom-hv-haptics: restore RC calibration mode after FIFO playing"
0d7ed2e07fd34713cab265113acf1fe34438631c input: qcom-hv-haptics: adjust frequency calibration sequence
7fd252175915a3e27390a5156bf3cd5b439f520b Merge "input: qcom-hv-haptics: adjust frequency calibration sequence"
3343f861dd7369eb0b19fdf046ce54725b56b2e1 input: qcom-hv-haptics: clear HW faults before enabling play
6c1fe6cb4fa4af6bec804675c040c52a023765df input: qcom-hv-haptics: Update sequence of reading STATUS_DATA
1625d8d142ce38b97fd4e9d072effa29281770fb input: qcom-hv-haptics: set effect to NULL in constant playing
680780f5e8376163a951d733e4c055b52875608e input: qcom-hv-haptics: notify HBOOST to keep VREG on during play
23b8d5475dfa013a7eebc212ba27e04880fe3e3e input: qcom-hv-haptics: update LRA period calculations
cf23f6122f8ae38ffdb2fdd360f2f5b9577428e2 input: qcom-hv-haptics: update RC_CLK_CAL_COUNT calculation
7d3ecfd796b7ebb803540accc3f9442f56655f5e input: qcom-hv-haptics: read CAL_TLRA_CL_STS from SDAM after boot up
880117aa48a3feb74a19097fab7b1c2201b4dd2e input: qcom-hv-haptics: toggle CAL_EN mode if HBST is in open loop
844516d943be72dc40e6b15e5aad30cc9fd7a3c9 Revert "input: qcom-hv-haptics: read CAL_TLRA_CL_STS from SDAM after boot up"
033055067a84181d85404d41888be1ddcbc641c4 input: qcom-hv-haptics: add LRA impedance detection support
d1b5bc1dcf4bcb1e8cd0ee9dd3891bac943d39c5 input: misc: qcom-hv-haptics: disable auto resonance for FIFO streaming
8ab1a27ae34c43efe4c497b603d54907af7d1766 input: qcom-hv-haptics: Disable haptics module during suspend
8e660a0581fb642d4a30a37c3cb745f5b1216849 input: qcom-hv-haptics: read CAL_TLRA_CL_STS from SDAM after boot up
39d4f12a3ab2736ff528b1ec69f526005be4e37f Merge "input: qcom-hv-haptics: Disable haptics module during suspend"
a6f1022c82c31d5165a66da7109a0adc9513f31f Merge "input: qcom-hv-haptics: read CAL_TLRA_CL_STS from SDAM after boot up"
c94df0b2f894401221ec1aad8212a55cb00c137b input: qcom-hv-haptics: only use 4-byte writes when refilling FIFO
1c0c561c7f26c9c88f5bdfa90f41cb1678b09b7b input: qcom-hv-haptics: correct register values when toggling RC_CLK_CAL
20a1939587be49c836f68133a1bcc73df7a02407 input: qcom-hv-haptics: switch API to trigger PBS for ISC configuration
12c83e632f8b4c4af4dcef7ce260bc609f954ef1 input: qcom-hv-haptics: add support to operate from non-HBoost regulator
b8790b3e4474a3aca36633609a019de0774f18ed input: qcom-hv-haptics: add mutex lock for FIFO play
9b308d8644fe7c72adb92d440f4b20a06c0d6efa input: qcom-hv-haptics: fix out of bound of FIFO samples array
66cd9cf31c2e2be8571aebc1a30203cddc381c31 input: qcom-hv-haptics: keep FORCE_VREG_RDY always set in non-HBoost case
a2451a5b29b431844bd7ea9b6b9eed2c30f78fb7 input: qcom-hv-haptics: toggle HAPTICS_EN bit before playing FIFO
915ab3fdc696892cd297a1e84f883d0c3ed218c7 input: qcom-hv-haptics: config interrupt in haptics_set_fifo()
999e081a264fb2fd7753779f589f4bf339bed801 input: qcom-hv-haptics: ensure HBoost is ready before the play
677f534e51a3f25532017016425c1609b3853cf1 input: qcom-hv-haptics: check playing effect pointer in IRQ handler
f744ad78f78e953b8d356c6444065084d63cea01 input: qcom-hv-haptics: update LRA frequency detection sequence
c04728a620a9b16edd840a7af18cc06743422a45 input: qcom-hv-haptics: Ignore checking HBoost status when SWR is playing
fbe34611ee41cb0690da989a32c64a09be0cb7f7 input: qcom-hv-haptics: reset haptics module if it's stuck in SWR mode
112211dd541615bf30b0e1b6176acd3d7f2e12a8 input: qcom-hv-haptics: Don't initialize swr regulator for HAP_CFG V3
c9754b807b68ca9861965ad6d37a9a6d2b6574d0 input: qcom-hv-haptics: ensure valid pointer when calling kfree
33686b66f11aa880f72fe4b7077f6d8fc52ee767 input: qcom-hv-haptics: Add support for non-hboost haptics
bce19700f78a71c1f2bdcb5f9149ad556c288f50 input: qcom-hv-haptics: Update the VMAX configuration
d09360cb9940baf83d8bbfe9e167b9e7d919d17f input: qcom-hv-haptics: Toggle RC_CAL_EN mode only for PM8350B
41004b86e313c7e10b98ecf82cd6d2fac4402863 input: qcom-hv-haptics: update FIFO real time fill status mask
5d7d9d76f643eda04f135092af614e39b9cce36b input: qcom-hv-haptics: ignore pattern_src when checking hBoost ready
3cb186f0324a00c5da7d2d01f70a00a422709897 input: qcom-hv-haptics: Update "get_fifo_length_us" with T_LRA_X
e51738b0a85a2ec0d602bc855232aa78f522313d input: qcom-hv-haptics: try with vmalloc() if allocate custom data failed
b09f20aa364e6800454bc253909eef407c60ef06 input: qcom-hv-haptics: use OL_TLRA if getting CL_TLRA failed
8c194abb0ec8b48a84bb3a404169cc6fc4841c01 input: qcom-hv-haptics: delay hBoost turning off
8d0283a368983c84ab18f922a84e1dc0cefd7eb4 input: qcom-hv-haptics: reset FIFO play logic when hBoost is busy
954033020494784e3b7776b4c3aab0019ab144ea input: qcom-hv-haptics: update sequence to get status data
810fcd9e1a5f8bfcde6e945a0c3fe69ce16d60bb input: qcom-hv-haptics: set Vmax before toggling HAPTICS_EN in FIFO play
b3a8a1b14306c8a44470f8352832f0ea682bd48d input: qcom-hv-haptics: config open-loop drive when hBoost is enabled
c38c0c90d733f47b5d15e0a14e747ce9b043fcc2 input: qcom-hv-haptics: discard 1-byte FIFO write for HAP_PTN_V2
7ce6eef9ba291d6dec586cce7373540a041b2dba input: misc: Validate input pattern count in pattern_s_dbgfs_write
cf1e9cc7998afd96d6c95d952cd550129687af24 input: misc: qcom-hv-haptics: Import xiaomi changes
```

## PBS source ancestry through the pinned endpoint

```text
c0edd814da1ebf451e5e0ece06ff36f3937e2fc1 soc: qcom: Add snapshot of QTI PBS driver
1d2e35e74ec264a153dcd478ce3770bb4fd88a3e soc: qcom: qpnp-pbs: add an API to trigger single PBS event
```
