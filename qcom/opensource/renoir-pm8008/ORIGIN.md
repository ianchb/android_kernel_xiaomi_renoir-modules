# Pinned source provenance

SM8350 endpoint: `2c0d4b8372fd7d9648f2ff140130387efe200b0f`.

## `drivers/mfd/qcom-i2c-pmic.c`

```text
5b36ca42b5f1ee705f1486490651c9c31c6cee1f  2018-11-12T17:26:44-08:00  Guru Das Srinagesh <gurus@codeaurora.org>
    mfd: introduce I2C PMIC controller
c4c94b5f5506600a7fde8765f94c49b453d909bf  2020-04-20T22:39:23+05:30  Anirudh Ghayal <aghayal@codeaurora.org>
    mfd: qcom-i2c-pmic: Toggle STAT pin at init
960615c3288a3049c4d3172d98ab0cff49699382  2020-04-29T12:21:10+05:30  Anirudh Ghayal <aghayal@codeaurora.org>
    mfd: qcom-i2c-pmic: Reduce the stat-toggle delay
```

## `drivers/regulator/qcom_pm8008-regulator.c`

```text
e3116a7023d77f55c3a9d687c5a8aa785fa667c1  2019-04-12T15:29:02+05:30  Umang Agrawal <uagrawal@codeaurora.org>
    regulator: add a regulator driver for the PM8008 PMIC
83c5fbd2f29423200d52d69f5e1b3dc35b8836bc  2019-11-15T18:36:44+05:30  Kiran Gunda <kgunda@codeaurora.org>
    regulator: qcom_pm8008: Add LDO OCP interrupt support
0a87e5a6418eab92863c6710707156de75150965  2020-01-09T16:53:39-08:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008: change reg property format from u16 to u32
cf34f94dd4d2ec031f3fc6c7747c3cc066ceb6fa  2020-01-09T17:50:53-08:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008: allow multiple PM8008 instances with unique names
4cff6add5dd930e684d25d74d171f5060833113b  2020-01-14T12:23:31-08:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008: correct parent supply voltage voting
9991ef652c57ddff1a171222b4c4a2377ad6400d  2020-01-23T17:07:44-08:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008-regulator: correct chip-en chip variable type
96edec9b748706d1a6d597dd8e4cf42aa0928075  2020-04-02T17:43:07-07:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008: remove explicit parent supply management
6c366b93fa7b62b0ef57bd125d7f6933396d821e  2020-04-03T13:30:14-07:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008: use private API for en_supply management
679a2d63cc166bfd33afe88226d0d204ed2f120b  2020-05-01T18:15:50-07:00  David Collins <collinsd@codeaurora.org>
    regulator: qcom_pm8008-regulator: avoid transactions after suspend
```

The complete final driver state at that endpoint is the hardware reference.
All 5.15 integration changes stay in external vendor modules. Runtime validation remains pending.
