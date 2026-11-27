# Pinned source provenance

SM8350 endpoint: `2c0d4b8372fd7d9648f2ff140130387efe200b0f`.

## `drivers/clk/qcom/gdsc-regulator.c`

```text
cee10e496545c704dd93d2a8ffa9e2fd24c23ba4  2016-08-04T22:12:44+05:30  Deepak Katragadda <dkatraga@codeaurora.org>
    clk: qcom: Add support for regulator based GDSC control
167c01a0af31d524b5971195fc73c6c9a237285f  2018-04-10T10:53:19-07:00  Deepak Katragadda <dkatraga@codeaurora.org>
    clk: qcom: gdsc-regulator: Place a min operational vote on GDSC parent
584cd27f0bda9b26eca24beff4bb8c9339ae24e8  2018-04-25T10:10:16-07:00  Deepak Katragadda <dkatraga@codeaurora.org>
    clk: qcom: gdsc-regulator: Add MMCX specific logic
8051a4930bf382b33efb0aae4af9ebfe7e1922f7  2018-04-23T18:00:50-07:00  David Collins <collinsd@codeaurora.org>
    clk: qcom: gdsc-regulator: add support for enabling retention registers
6b6686a7b4a2f62d85dd15571321060e0501e37a  2019-04-03T12:08:12-07:00  David Collins <collinsd@codeaurora.org>
    clk: qcom: gdsc-regulator: refactor gdsc_probe() to reduce complexity
eade63525a85e950f46edb681c9ac12eb5250b10  2018-05-16T11:00:29-07:00  Deepak Katragadda <dkatraga@codeaurora.org>
    clk: qcom: gdsc-regulator: Remove polling logic when disabling GDSC HW CTL
1920eabf61835fac317965cbd03e3a07b1d67206  2018-10-05T00:08:22+05:30  Taniya Das <tdas@codeaurora.org>
    clk: qcom: gdsc: Remove global mutex lock in enable/disable callbacks
af0883bb39881b33928429b2ad7611aa028b4c4c  2020-01-31T14:06:22-08:00  Vivek Aknurwar <viveka@codeaurora.org>
    clk: qcom: gdsc-regulator: Add support for proxy consumers
5b2e722764e84b9e1393be352e0e9eb08f640918  2020-03-18T22:11:45-07:00  Vivek Aknurwar <viveka@codeaurora.org>
    clk: qcom: gdsc-regulator: Remove regulator voltage level voting
22d661f8fa1a12c29debec4e94e7f353436da5c7  2020-04-06T18:14:49-07:00  David Collins <collinsd@codeaurora.org>
    clk: qcom: gdsc-regulator: remove explicit parent supply enablement
ef544b620fd6f37c35f00f0bd0032fc426dd2320  2020-03-26T00:36:26-07:00  Vivek Aknurwar <viveka@codeaurora.org>
    clk: qcom: gdsc-regulator: Add support for votable GDSCs
98d345a332256441c69bd04f7dcd92b66b5c4e1d  2020-05-01T17:16:04-07:00  David Collins <collinsd@codeaurora.org>
    clk: qcom: gdsc-regulator: correct gdsc_disable() success return value
c503ce604acb876bcd8bae1ce9f7550a0d63888c  2020-05-07T01:17:42-07:00  Vivek Aknurwar <viveka@codeaurora.org>
    clk: qcom: gdsc-regulator: Poll PWR_ON during GDSC HW to SW mode switch
2c30b06474b0bc5ebb9cbec208c252b4147dc940  2020-05-29T18:10:11-07:00  Vivek Aknurwar <viveka@codeaurora.org>
    clk: qcom: gdsc-regulator: Fix using uninitialized variable
a1cd991f30bdbae06f9b212102a7d9e9ba1646d3  2020-04-10T14:59:01+05:30  Naveen Yadav <naveenky@codeaurora.org>
    clk: qcom: gdsc-regulator: Add support to skip GDSC disable
6cf1bd40649c855b71e7345b2b5ad4e5a053c4ca  2020-05-12T19:32:02+05:30  Naveen Yadav <naveenky@codeaurora.org>
    clk: qcom: gdsc-regulator: Update support to skip GDSC disable
2cc43ca94216b194cd41afbbdee52b05ea892914  2020-10-30T15:25:03+05:30  Taniya Das <tdas@codeaurora.org>
    clk: qcom: gdsc-regulator: Extend the support for ACD reset
db9bcd7bd9ec24f12c924282e059d84e5c2cfff3  2021-02-23T08:22:04+05:30  Jagadeesh Kona <jkona@codeaurora.org>
    clk: qcom: clk-debug: Add support to dump GDSC registers
d6b9862907037f109bfc45bf5004f40bfca2f8d3  2021-02-26T21:14:14+05:30  Jagadeesh Kona <jkona@codeaurora.org>
    clk: qcom: gdsc-regulator: Remove regulator_lock() call from GDSC driver
2bf474bf4b915191d77203d678801f31fb4a1004  2021-03-01T17:34:35+05:30  Taniya Das <tdas@codeaurora.org>
    clk: qcom: gdsc-regulator: Add missing support
c9a726af713836f57c9cccf1842d858c7f448989  2021-05-07T12:52:31+05:30  Taniya Das <tdas@codeaurora.org>
    clk: qcom: gdsc: Update the BLK_ARES assert/deassert delay
87d7af180e23eca158d638cb62c9488a0f35e77e  2021-05-24T17:06:50+05:30  Jagadeesh Kona <jkona@codeaurora.org>
    clk: qcom: gdsc-regulator: Dump consumers of GDSC
e933048eb1b8a228b8f501022a6531732e013524  2022-02-08T11:39:12+05:30  Jagadeesh Kona <quic_jkona@quicinc.com>
    clk: qcom: gdsc-regulator: Add debug logs for gdsc set mode
```

The complete final driver state at that endpoint is the hardware reference.
All 5.15 integration changes stay in external vendor modules. Runtime validation remains pending.
