# Final review — PlatoVision

**[Inference] Verdict:** The aim changes are worth shipping, with a few targeted safeguards. Keep the existing hold policy, rail laws and 15 ms contact delay for this release. The strongest remaining concern is the reliability of wood-only detections.

## 1. Shipping decisions

| Change | Decision | Reason |
|---|---|---|
| 1. Stick search at ±5° | **Ship** | Recovers a geometrically reliable long shaft. The documented eight jumps disappear. |
| 2. Mid-guide wood search | **Ship with a change** | The hard 1° switching threshold can itself produce flicker. |
| 3. Short-guide unrestricted wood search | **Ship with a change** | Strong measured benefit, but an unrefined wood candidate can override the guide by almost 180°. |
| 4. Independent wood search | **Ship with a change** | Excellent recovery of 203 missing frames. Needs explicit protection against false positives and ring displacement. |
| 5. Bilateral placement-line rejection | **Ship** | Correct geometric principle, with regression coverage for translucent sticks. |
| 6. Cue-edge artifact rejection | **Ship with a change** | Good conservative approach. Use the same centre and radius as the collision engine. |

### Code findings

**[From files] Change 1 — `final_diff.patch:164–179`.** The first valid candidate wins, always searching −5° before +5°.

**[Inference]** If both candidates qualify, prefer the stronger fit using span, residual and centre offset. This is a minor improvement, not a release blocker. The original 5.2R shaft remains outside this branch's acceptance range.

**[From files] Change 2 — `final_diff.patch:190–204`.** Wood replaces the guide abruptly when disagreement exceeds 1°. The subsequent refinement can also move the selected direction without another agreement check.

**[Inference]** This discontinuity is a plausible explanation for the remaining 1.0–1.2° flickers. Test a continuous transition:

\[
d=|\operatorname{wrap}(\theta_s-\theta_g)|,\qquad
w=\operatorname{smoothstep}(1^\circ,2^\circ,d)
\]

\[
\theta=\theta_g+w\operatorname{wrap}(\theta_s-\theta_g).
\]

Use the final refined shaft direction when calculating \(d\). This introduces no temporal lag. The risk is retaining some biased guide contribution. Accept only if independent recordings show fewer flickers without worse launch accuracy.

**[From files] Changes 3–4 — `final_diff.patch:192–204,210–244`.**

Two implementation details deserve attention:

- An unrefined wood detection changes `aim.direction` while leaving `aim.stick.valid` false and preserving the original guide confidence.
- The unconditional final shaft search also overrides a **valid ghost ring** whenever the ring's own stick refinement fails. This broadens the change beyond the stated no-guide/no-ring case.

**[Inference]** Record wood-only as a distinct source with its own confidence. Require stronger shaft evidence for large disagreements, particularly when overriding a valid ring. Add negative tests containing wood-coloured rails, aligned balls, UI decorations and genuinely empty aiming scenes.

The supplied patch omits the existing shaft acceptance implementation, so its false-positive resistance cannot be independently verified here.

**[From files] Change 5 — `final_diff.patch:41–88`.** The side check measures colour similarity between two pixels. It never establishes that either pixel is actually felt. Additionally, `tested >= 10` permits rejection from roughly half a radius of visible background near a boundary.

**[Inference]** Ship the current version. Add boundary and uniform-background regression tests. The three remaining placement frames merit inspection. The synthetic placement colours in `final_tests.patch` also differ from the documented recording colours.

**[From files] Change 6 — `final_diff.patch:108–146,274–281`.** The filter receives `aim.start` and `refinedCue.radius`. The earlier pipeline excerpt uses the outline centre for physics and the table's drawn radius for contact.

**[Inference]** Pass the actual physics centre and drawn radius into the filter. Otherwise the two stages can disagree about whether a ball overlaps. Also make the bounds checks for `color()` explicit unless `feltness()` guarantees the identical rounded coordinates are safe.

Keep the conservative colour test. Add near-rail, clustered-ball, partially occluded and felt-coloured ball tests. The current white-stripe test draws a solid white disc. Require zero verified genuine touching balls removed.

## 2. Measurement review

**[From files — §B]** Combined flickers fell from 69 to 23, a **66.7% reduction**, with 386 additional drawn frames and zero reported losses inside the selected windows. The largest reported increase in aim-stage P95 is 0.36 ms.

**[Inference]** These are convincing development results. Four qualifications remain:

1. **Independence.** The thresholds were selected using these recordings. Treat all three as development recordings for these changes.
2. **Launch comparison.** Comparing each build's last available frame mixes detection accuracy with coverage. Report both same-timestamp paired error and last-available error, including frame age. The two reported regressions above 0.1° illustrate this distinction.
3. **Flicker threshold.** Since the detector switches at 1° and the metric counts excursions above 1°, also publish counts at 0.5°, 1.5° and 2°, plus P95 angular excursion. Otherwise an improvement might simply move flickers below the counting threshold.
4. **Timing.** The reported cost is comfortably within budget on these clips. The discarded loaded runs and single retained 0042 pair limit confidence in tail latency. Report all pairs separately and measure P99 specifically on frames invoking the unrestricted search.

The persistent 10.98° launch error at 594.73 s deserves manual classification before claiming that large direction errors are resolved.

**[From files — §B]** The 0040 near-zero-contact count is reported as zero in both builds despite the documented 114.98 s example.

**[Inference]** Reconcile the window membership and contact definition. Similarly, classify the eight residual 0041 contacts individually before tightening change 6. Genuine frozen-ball contacts belong in the retained population.

## 3. Contact delay

### Keep 15 ms for this release

**[From files — §C]** Relative to 15 ms, the 10 ms alternative changes median error as follows:

| Sample | 10 ms minus 15 ms |
|---|---:|
| Old, <0.5 | +0.75° |
| Old, 0.5–0.8 | +0.24° |
| Old, ≥0.8 | −0.39° |
| 0040, 0.5–0.8 | +0.09° |
| 0040, ≥0.8 | +0.91° |
| 0041, <0.5 | +0.20° |
| 0041, 0.5–0.8 | −1.53° |
| 0041, ≥0.8 | −6.59° |

**[Inference]** I revise my earlier provisional preference for testing 7.5 ms as the compromise. The new charge-stratified evidence makes **10 ms the more useful next challenger**. The evidence still falls short of justifying a universal replacement.

The 0041 high-charge effect is substantial and deserves continued investigation. However:

- Randomly drawing old strokes destroys recording-level dependence. The 0/2000 result establishes rarity under that particular resampling procedure. It does not establish the probability of encountering another 0041-like session.
- Matching charge alone leaves cut angle, impact parameter, path length, spin and correction magnitude uncontrolled.
- Video timestamps measure delivered frames. They cannot establish the game's internal physics timestep.
- The chronological learner's 20° threshold was selected on the evaluation data. Its apparent success is exploratory.
- The cue-impulse errors of 9.6–16.6° at medium and large cuts make that estimator unsuitable for live adaptation. I withdraw my earlier recommendation to pursue it as the primary live estimator.

**[From files]** Section C's old high-charge result at 15 ms is 5.99° on 132 strokes. The previous `contacts.csv` gave 7.64° on 134 December 4–11 high-charge rows. The 0041 high-charge count also changes from 14 to 12.

**[Inference]** Document the exclusions, recomputation and population differences before comparing conclusions across these studies. The omitted 0042 contact results are appropriately classified as unmeasured.

### The deciding test

**[Inference]** Freeze 15, 10 and 5 ms now. Evaluate them on fresh, badge-confirmed owner recordings with strong direct cuts at several powers.

- Balance cut geometry across sessions, especially corrections predicted above 10°.
- Compare paired per-stroke errors, weighted equally by recording.
- Report median, P90, false pocket predictions, missed pockets and coverage by charge.
- Bootstrap whole recordings, following `SHARED-MEMORY.md §6`.
- Promote 10 ms only if its recording-weighted improvement has a 95% confidence interval excluding zero and it causes no material deterioration in lower-power accuracy or pocket decisions.

If the optimal correction repeatedly splits by session after matching geometry, invest in live struck-ball tracking before implementing the learner.

## تحديثات مقترحة للذاكرة المشتركة

- **[From files]** Aim fixes reduce selected-window flickers from 69 to 23 and recover 386 frames. These are development results.
- **[Inference]** The hard 1° wood-selection gate may explain residual threshold-sized flickers.
- **[Inference]** Wood-only detections require distinct confidence and explicit handling of valid competing rings.
- **[From files]** Cue-only impulse estimation is insufficiently accurate for medium and large cuts.
- **[Inference]** Retain 15 ms. Freeze 10 ms as the principal independent challenger. Session-dependent collision timing remains unproven.

Read-only review completed using the supplied patches, measurements and shared memory. No builds, replays or file changes performed.