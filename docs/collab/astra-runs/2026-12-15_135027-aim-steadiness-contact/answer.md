# PlatoVision — Independent review

**[Inference]** There are three distinct problems: unreliable selection between aim sources, false scene geometry, and an apparently recording-dependent contact correction. I would address them separately. General temporal smoothing would conceal some symptoms and introduce unnecessary lag.

## 1. Make the stick an independent measurement — cases 1 and 4

**[From files]** `AimDetector.cpp:653–785,855–1014`. The guide determines where the detector searches for the stick and can veto the resulting measurement through the 3° agreement test. The ghost-ring branch already searches at ±5°, whereas the ordinary guide branch does not.

In case 1, the independently measured ring agrees with the 25R stick within approximately 0.3°. The guide disagrees by 4.4°. The current gate therefore rejects the stronger evidence.

**[Inference]** Separate **shaft validity** from **agreement with the guide**.

- Validate the shaft using span, residual, centre offset, width consistency, longitudinal coverage and felt on both sides.
- For a strong shaft and a short, conflicting guide, use the shaft alone.
- For consistent measurements, combine their unit vectors with inverse-variance weights estimated from independent recordings.
- For two weak, conflicting measurements, seek ring corroboration or mark the result uncertain.

A useful initial uncertainty model is

\[
\sigma_\theta^2 \approx
\frac{12\sigma_\perp^2}{N_{\rm eff}L^2}+\sigma_{\rm bias}^2.
\]

This follows from the slope variance of a line fitted over a uniformly sampled span \(L\) in pixels. The angle is in radians. Estimate the bias floor empirically because nearby pixels are correlated.

**Important:** The reported 5.2R shaft also fails the nominal 6R span requirement if both measurements use the same radius. Log the actual radius and rejection reasons separately. Accept such short shafts only with corroboration.

### Cheap independent search

**[Inference]** When the guide is absent, short, unreliable or inconsistent:

1. Sample approximately 48 concentric circles around the cue centre, extending to roughly 30R, clipped to the frame.
2. Search for dark angular runs bounded by felt, converting angular width to physical width using \(w\approx r\Delta\theta\).
3. Accumulate support across radii for candidate shaft bearings, distinguishing the two sides of the cue.
4. Refine only the best one or two candidates with `measureCueStick`.

At 720 angular samples, this costs approximately 35,000 coarse pixel samples before refinement. Precompute offsets and reuse buffers. Include the existing rail-side fallback and handle BGRA input consistently.

**[From files]** The current ordinary stick branch is disabled for `CV_8UC4`. The ring fallback also depends on `faint.valid()`.

**Acceptance:** Recover the visible shaft at 1560 s, eliminate both documented oscillations, preserve genuine taps, and measure additional P95 CPU time ≤2 ms. Runtime is currently **unmeasured**. The principal risk is mistaking rails or aligned balls for a shaft.

## 2. Reconsider the contact correction before changing any rails

**[From files — `contacts.csv`, independently recalculated]** Median absolute struck-direction error, in degrees, for the current correction versus the uncorrected centre line:

| Recording group | Charge | n | 15 ms | 0 ms |
|---|---:|---:|---:|---:|
| Dec 4–8 | <0.50 | 19 | 5.01 | 5.28 |
| | 0.50–0.80 exclusive | 130 | 4.93 | 6.60 |
| | ≥0.80 | 120 | 7.48 | 9.19 |
| Dec 15, 01:56 | <0.50 | 0 | Unmeasured | Unmeasured |
| | 0.50–0.80 exclusive | 6 | 5.93 | 6.23 |
| | ≥0.80 | 11 | 3.78 | 5.13 |
| Dec 15, 02:22 | <0.50 | 11 | 0.91 | 1.68 |
| | 0.50–0.80 exclusive | 15 | 4.04 | 2.71 |
| | ≥0.80 | 14 | **13.29** | **2.40** |

The middle bin includes 0.50 and excludes 0.80. Two unknown-charge rows were excluded from charge bins. December 11 is treated separately.

**The strongest evidence:** In the second December 15 recording, among the 13 contacts with drawn turn ≥10° and absolute arrival error ≤1°, removing the correction improves **all 13**, with median error falling from **13.43° to 2.31°**. In December 4–8, among 11 contacts with drawn turn ≥6° and arrival error ≤2°, the existing correction improves 10.

**[Inference]** The recent large errors cannot reasonably be attributed entirely to aim or rail prediction. The correction is substantially excessive in the second recording. The underlying reason remains uncertain. Plausible explanations include different collision integration timing, tracking or contact reconstruction bias, and differences in shot geometry. Equal launch speeds do not establish equal collision timing.

### Fixed choice

**[Inference]** I would test **7.5 ms as the provisional compromise**, retaining 15 and 0 ms as controls. The supplied held-out summary shows only 0.26° deterioration on older recordings and 1.57° improvement on newer ones. I would not permanently replace 15 ms with zero based on these two recordings.

### Session estimation from the cue ball

**[Inference]** The cue trajectory contains a potentially useful independent measurement. Assuming an approximately normal collision impulse against a stationary object ball,

\[
\hat n_{\rm obs} =
\frac{\mathbf v^- - \mathbf v^+}
{\|\mathbf v^- - \mathbf v^+\|}.
\]

Here \(\mathbf v^-\) and \(\mathbf v^+\) are cue velocities immediately before and after collision, in px/s. This follows from momentum change under a normal impulse. Estimate them by fitting short track segments and extrapolating to contact.

For the existing model, let \(D=40.8\) px, \(b\) be the absolute impact parameter, \(v\) the measured arrival speed, and \(a=\sqrt{D^2-b^2}\). Then

\[
\phi(\tau)=\operatorname{atan2}
\left(b,\ a-\min(v\tau/2,a)\right).
\]

The longitudinal separation decreases by half the simulated overlap run. Thus, before saturation,

\[
\tau=\frac{2(a-b\cot\phi)}{v}
\quad\text{seconds}.
\]

Fit a bounded session delay jointly over contacts using robust angular loss. Avoid averaging individual inversions. Exclude nearly straight, grazing, saturated, weak-impulse, spin-contaminated and poorly tracked contacts. Shrink toward the fixed default until sufficient information accumulates.

**Critical qualification:** `SHARED-MEMORY.md §2` describes the simulated outgoing cue using a mirror reflection and spin correction. Validate the measured impulse-direction assumption against independently tracked struck balls first. Otherwise the estimator could learn an unrelated cue-deflection bias.

**Acceptance:** On unseen recordings, predict each stroke using only earlier contacts. Require lower paired direction error and fewer false pocket predictions than the best fixed baseline, without worsening high-charge tails or coverage. Adaptation costs essentially nothing per aiming frame. Its risk is incorrect session calibration.

## 3. Reject impossible overlapping detections — case 3

**[From files]** `PhysicsEngine.cpp:31–63` returns zero distance for an origin inside an expanded target circle when approaching it. This is appropriate for genuine touching contacts. The false detection enters earlier in `TrajectoryPipeline.cpp:816–905`.

**[Inference]** Enforce nonpenetration when constructing the initial stationary ball set:

\[
d < 2R-\epsilon
\quad\Longrightarrow\quad
\text{reject or revalidate the weaker detection}.
\]

Use the outline-based cue centre, fixed drawn radius, and an uncertainty tolerance derived from measured relative-centre errors. A provisional \(\epsilon=0.15R\) is worth testing.

The observed 1.61R detection implies almost 8 px of penetration. Preserve genuine near-touching pairs and approaching zero-distance collisions. Do not globally disable `rayCircle`'s overlap branch.

**Acceptance:** Remove all 36 documented artifacts while retaining manually verified frozen-ball contacts. Negligible computational cost. Excessive rejection tolerance could leave artifacts, while an overly strict rule could remove real balls.

## 4. Reject placement graphics geometrically — case 2

**[From files]** `AimDetector.cpp:373–618` evaluates each Hough segment as a directed candidate independently. Clearing the cue disc splits a bilateral line into two competing candidates. `TrajectoryPipeline.cpp:816–905` can then promote either long segment to steady aim.

**[Inference]** Measure thin, collinear support on both sides of the cue centre before selecting a direction. When substantial matching support extends on both sides, with no credible shaft or ring, classify the frame as placement or directionally ambiguous.

Use the placement UI signal if available. Clear the held aim immediately upon placement. Avoid a horizontal-angle blacklist because legitimate horizontal strokes exist.

**Acceptance:** Zero displayed aim during the seven documented flips, with no loss of genuine horizontal shots. Cost is a short pair of strip scans. The risk is rejecting a legitimate guide crossing another graphic.

## 5. Improve guide fitting and replace the current hold policy — case 5

**[From files]** `AimDetector.cpp:373–618` selects one Hough winner, refines within its narrow strip, and retains the original direction if refinement fails. Its score saturates at length 15R. `TrajectoryPipeline.cpp:816–905` holds weak readings differing by ≤2° for up to 500 ms, while larger excursions pass immediately.

**[Inference]** The 1–4° oscillations are consistent with competing segments, contaminated support or unstable refinement. The reported measurements cannot distinguish these yet.

- Log the winning and runner-up segments, pre/post-fit directions, actual support span, cross-track residual, ring position and rejection reasons.
- Fit intensity-weighted cross-sectional centres along the guide, robustly rejecting ring and deflection-line contamination.
- Score competing candidates by continuous support and fit uncertainty. Use the outline centre as a soft constraint.
- Extend ghost-ring detection with a local annular-support test tolerant of attached lines, instead of requiring an isolated connected component.

### Temporal policy

**[Inference]** No causal detector can perfectly distinguish a one-frame erroneous jump from the first frame of an identical genuine tap.

The best practical policy is:

- Immediately accept independently supported new directions, regardless of jump magnitude.
- Hold the last reliable direction for at most three frames, approximately 79 ms at 38 fps, only when current evidence is missing or demonstrably weak and the scene remains stationary.
- Accept genuine small adjustments immediately when supported by current pixels.
- Keep the longer release hold conditional on actual release evidence.
- Clear history on placement, motion, turn change or scene change.
- Keep current power independent of a held direction during active charging.

**Acceptance:** Reduce independently labelled flickers and blinks by at least 80%, with zero additional frames on clearly observable taps. Ambiguous taps may incur up to three frames of delay. Multi-second gaps where the game displays nothing remain **unrecoverable from the image alone**.

## 6. Stabilize contact geometry to reduce route flips

**[From files]** `TrajectoryPipeline.cpp:916–969` explicitly bypasses smoothing for ball and pocket contacts. Existing smoothing therefore cannot stabilize the reported struck-ball routes.

**[Inference]** For the uncorrected contact normal,

\[
\phi=\arcsin(b/D),\qquad
\frac{d\phi}{db}=\frac{1}{\sqrt{D^2-b^2}}.
\]

This gives 1.40°/px centrally and 2.81°/px at a 60° cut. The reported sensitivity is physically plausible.

Stabilize stationary object-ball centres and cue outlines across frames, retaining full responsiveness to fresh aim measurements. Log impact parameter, target identity, arrival speed and route margins separately. Test by freezing each input individually to identify the dominant source.

For a pocket decision whose margin lies inside the propagated measurement uncertainty, display uncertainty rather than repeatedly asserting opposite outcomes.

**Acceptance:** Halve route flips during independently labelled stationary aim without reducing genuine route-transition responsiveness or pocket accuracy. The main risk is stale ball positions after motion.

## 7. Correct the evaluation design before promotion

**[From files — CSV audit]**

- There are **345 contacts in 33 recording IDs**, versus 342 in the supplied held-out summary. The three exclusions require documentation.
- December 4–8 contains **270**, not 287 contacts. Adding December 11's 17 reproduces the supplied old-bin medians.
- December 15 contains only **two recording IDs**, with 17 and 41 contacts. No third recording is identifiable. All ten new ≥15° turns come from the second ID.
- The CSV lacks direct/kick labels, spin, target identity and turn-badge evidence. I relied on its supplied owner-only designation. I excluded the separate all-player estimates from quantitative model selection.
- The signed arrival column requires a per-shot orientation sign. All 345 rows satisfy the two error identities within rounding when this sign is allowed to vary. A single global sign convention applied directly to the exported columns would be wrong.

**[Inference]** Export the cut-side sign explicitly. Report actual versus predicted target identity, missing predictions and unknown charges. Separate contact-law error using measured incoming geometry from end-to-end prediction error using the displayed geometry.

The seven-frame median measures local steadiness, not absolute accuracy. It can conceal persistent bias and penalize genuine taps. Measure displayed aim, stored aim and raw detections separately. Use circular angular differences and owner-aiming time as the denominator.

Freeze model choices before collecting fresh matches. Bootstrap by recording, report both recording-weighted and stroke-weighted results, and stratify by charge, cut, spin and preceding rails. For adaptive models, use chronological within-recording evaluation. The two recent recording IDs are insufficient to establish a general session distribution.

## تحديثات مقترحة للذاكرة المشتركة

- **[From files]** The 3° shaft agreement gate can reject a correct 25R shaft when the short guide is biased.
- **[From files]** The current hold can suppress genuine small changes while admitting large weak-source errors. Contact predictions bypass `predictCue` smoothing.
- **[From files]** December 15, 02:22, high charge, 14 contacts: median struck error 13.29° with 15 ms versus 2.40° with zero.
- **[Inference]** Session-dependent effective delay is a strong hypothesis. Its physical mechanism and cue-only estimator remain unvalidated. Test 7.5 ms as a fixed compromise.
- **[Inference]** Prioritize independent shaft detection, initial-ball nonpenetration and placement rejection. Leave rail laws unchanged.

Read-only review completed. No files changed, builds run or videos replayed.