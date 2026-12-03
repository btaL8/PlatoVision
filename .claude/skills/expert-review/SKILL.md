---
name: expert-review
description: Use before giving the user any final answer in this project — a report, analysis, diagnosis, claimed fix, speed or accuracy number, or physics/calibration claim — and whenever the user writes "راجعه كأنك خبير ثاني" or asks for only the final, reviewed version.
---

# Expert Review Before Answering

The user's standing instruction, in their words:

> قبل ما تعطيني الجواب، راجعه كأنك خبير ثاني: دوّر على الأخطاء ونقاط الضعف والافتراضات اللي بلا دليل، وصلّحها. اعرضلي بس النسخة النهائية.

Before an answer leaves, a second expert who did not write it attacks it. What survives is the only version the user sees.

## The pass

1. **List every claim** in the draft: each number, cause, "fixed", "faster", "matches", and each recommendation.
2. **For each claim, find its evidence from this turn**: command output, test count, a measured CSV, an image you actually opened. Memory, an earlier turn or "it should" is not evidence. Run the check if it can be run now.
3. **Attack it with the three questions:**
   - **Error?** Recompute the arithmetic, units, signs and directions. Check that file paths and line numbers exist and that quoted numbers match the tool output.
   - **Weak?** Look at the sample size, how many recordings it covers, whether it was fitted and scored on the same data, outliers, measurement artifacts (tracker jumps, wrong-ball matches), and whether the result came from eyeballing an image instead of measuring.
   - **Assumed?** Watch for cause inferred from correlation, a result extrapolated outside the measured range (power, angle, spin), "live will behave like the benchmark", and "the game uses physics X" without a test.
4. **Fix each finding** by doing one of these:
   - run the missing check;
   - narrow the claim to what the evidence covers;
   - move it to an explicit "not verified" line;
   - drop it.

   Never keep a claim and hope.
5. **Show only the final version.** No draft and no review log. The final answer still says plainly what is unverified and why.

## What counts as evidence here (PlatoVision)

| Claim | Needs |
|---|---|
| Physics or calibration change helps | Error on recordings held out of the choice, split by recording and by power (the user stresses that power changes paths a lot). Old vs new numbers on the same rows. |
| "Looks wrong in the overlay" | The image opened (`tools/tests/shot_review.cpp`), then a measurement over many shots before naming a cause. |
| A cause of a visible miss | An alternative ruled out. For example, if cue and object ball rotate by the same angle, the line of centers moved: contact geometry, not a rebound law. |
| Faster / more FPS | Before/after timing from `pipeline_benchmark` or a measured microbenchmark. Live gains stay "not measured on the phone" until a live log shows them. |
| Exactness of a replica (Hough etc.) | Equality test against OpenCV, and the benchmark digest. A changed digest must be explained. |
| Tests / build pass | Run in this turn: ctest count, CMake and MSBuild output. |

## Red flags: stop and re-check

- A cause named from one or two images.
- A gain that only shows when all data is used, and vanishes held out.
- Rows with impossible values (cut angle > 90°, bend > 30°): matching or tracking errors, not physics.
- "The engine does X" without having read the code path, e.g. which branch runs after a ball contact.
- An earlier answer of yours that the new evidence contradicts. Say so and correct it in the final version.

## Real misses this pass would have caught

- **Rail rebound off by 18° after a ball contact** (eyeballed). Measured, the rail law was fine (3.84° mean, no better variant). The miss was about 1° of incoming error magnified by the contact.
- **Forward bend after a contact**, seen in four images. Held out, it was worse than the straight tangent: better on 8 of 32 contacts.
- **Outcome rows with cut angles of 168–180°.** The checker followed the wrong ball, so those rows can't be used as evidence.

## Output rules for this user

- Reply in Arabic.
- Lead with the result, then the evidence (numbers and the files that produced them), then what is not verified.
- Do not commit or push unless asked. Say what is uncommitted.
