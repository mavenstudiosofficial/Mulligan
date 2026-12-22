# Mulligan Keep project review · 22 December 2026

**Fix the missing artifact payout and the guard stun trigger first.** Both affect ordinary play. All 18 existing MulliganKeep automation checks passed on the latest Editor module. The suite does not check these two outcomes.

This review used the working tree based on `aab31145`, Unreal 5.5.4 Development, isolated profiles and scripted actions. The Editor module changed during review. The final suite and reward retry used the December 22 02:01 local build. The [earlier playtest follow-up](Playtest-2026-12-22.md) covers tutorial, menu and lever fixes. No gameplay changes were made in this review.

## 1. Extraction ignores the artifact's advertised gem value

**High · reproduced twice with two living players.** The host picked up Moon Bell and gained extraction eligibility. The card in hand said it was worth eight gems on escape and its numeric value was 8. Both players saw a successful extraction. Each player's saved balance matched the smaller payout on screen.

| Ordinary gems supplied | Advertised bonus | Expected team total | Reported team total | Saved per player |
| ---: | ---: | ---: | ---: | ---: |
| 6 | 8 | 14 | 6 | 3 |
| 10 | 8 | 18 | 10 | 5 |

The expected totals use the card promise. An even split would give 7 and 9 per player. Even if the bonus belongs wholly to the carrier, neither player received it.

[The roster](../../Source/ProjectSneak/Private/PSGameState/RunRoster.cpp#L29) captures the pawn's existing gem count. [Settlement](../../Source/ProjectSneak/Private/PSGameState/RunRewards.cpp#L318) sums those counts. In both runs the pickup left that count unchanged and settlement never added the card value. The older player-controller graph references `GemValue`. The current results flow needs one authoritative place to award it.

**Regression check.** With two living players and known ordinary loot, take each artifact through the exit. Verify the exact team total, each player's share and both saves after relaunch. Repeat with the guest carrying, then with a drop and recovery. Check that a wipe, an ordinary End Run or a repeated receipt cannot pay the bonus. Floor 2's En-Poisson promises 20 gems and floor 3's Meganip promises 32. An older successful floor 2 recovery recorded zero gems. Retest both deeper floors on this build.

Local evidence under `Saved/ContinuitySecond` is in `Run-20261222-015745-321` and `Run-20261222-021858-274`. In each `Results.json`, the host and guest arrays contain end reason, visible summary count, team gems, personal payout, pawn gems and saved gems. The tests positioned the carrier at the real pickup and exit, bypassing traversal. A preliminary Python-triggered overlap dispatched the guest widget on the host. The two runs above used the project's native overlap helper and showed both summaries. The historical comparison is `Saved/ContinuityQA/Artifact/Run-20261208-055705-572/Results.json`.

## 2. Glacial Heart triggers on the wrong damage

**High · reproduced on a local dungeon host.** The card promises a freeze when shield is lost. With the guard inside the ability radius, the following occurred.

| Action | Observed |
| --- | --- |
| Apply 0.25 damage without the card or shield | Health fell from 2 to 1.75. The guard became inactive and logged a five-second stun. |
| Let the guard recover. Play Glacial Heart as Support | Shield rose to 1. The ability flag became true. |
| Deal exactly 1 damage | Shield reached zero. Health stayed at 1.75. The guard stayed neutral and the ability remained armed. |
| Deal another 0.25 damage | Health fell to 1.5. The guard was stunned and the ability flag cleared. |

In `BP_Player → EventGraph → Glacial Heart Card Ability`, the branch `K2Node_IfThenElse_12` has an unconnected condition set to true. Execution comes from `OnHealthChanged`. [The damage handler](../../Source/ProjectSneak/Private/GAS/SharedAttributeSet.cpp#L122) broadcasts health damage when damage remains after shield absorption. The reset runs after an enemy cast succeeds inside the overlap loop.

**Regression check.** Require an armed effect and an actual reduction in shield. Consume the effect once even when no enemy is nearby. Verify no free stun without the card, one burst on shield loss, no second burst on health damage, and matching host and guest behavior. Confirm whether partial shield loss should trigger it. Test the advertised effect on teammates too.

Local evidence is in `Saved/ContinuitySecond/Run-20261222-020942-423/Results.json` and `Host.log`. The exported graph is under `Saved/ProjectReview/Audit-20261222-021050/graphs/Blueprints/Player/BP_Player/EventGraph.t3d`.

A repeat with 0.5 health damage and the guard about 6.75 m away reproduced the full sequence in `Run-20261222-022124-356`. Two intermediate attempts were excluded from the shield comparison because the guard moved out of range in one and interrupted card setup in the other.

## 3. Content and release checks

| Priority | Finding | Follow-up |
| --- | --- | --- |
| Medium | The rendered game log reported 36 instances of translucent `MI_Ghost` on the Nanite mesh `ghost_02__1_` during the two deaths. The renderer rejects that material combination. | Compare ghost appearance from both viewpoints in a rendered build. Test a non-Nanite component for the translucent version. The log alone cannot establish what players saw. |
| Medium | Two Wwise events failed to post on component `Ak` at 01:26:49 and 01:28:05 UTC in the same session. | Capture event name and owner on the next rendered dungeon run. The affected cue is still unidentified. |
| Medium | The newest package under `Saved/ShippingBuilds` predates the December 22 changes. The December 8 packaging diagnostics passed. | Make a fresh package before external testing. Verify the fixes, Steam identities and invites, input on real controllers, loading feedback and the two regressions above. |
| Low | Loading the old redirector `/Game/ProjectSneak/WBP_MainMenu` failed. It points to an empty `Blueprints/WBPs/WBP_MainMenu` package. The registered UI panel sheet references `Blueprints/UI/WBP_MainMenu`, which loaded successfully. | Verify any hard-coded paths before cleaning up old packages. No active menu failure was reproduced. |
| Low | Unreal skipped eight packages in `Content/Art/HDA` due to an unknown custom version, including the stair and wall tools and a test map. | Check the authoring plugin and asset versions before editing those tools. No runtime dependency was established. |
| Low | [Run receipts](../../Source/ProjectSneak/Private/PSPlayerState/PSPlayerStateRunRewards.cpp#L21) accumulate in a saved array. Each settlement searches the full history. | Measure a long-lived profile and design retention that preserves duplicate-payment protection. No slowdown was measured here. |

Evidence includes `Saved/Logs/ProjectSneak_2.log`, `Saved/ShippingBuilds/20261208-032338-052` and the two logs in `Saved/PlaytestFix/Survey-20261222-015200-407` and `Saved/PlaytestFix/Rescan-20261222-021934-935`. The first asset pass reported a failed import. The retry loaded the active widget and queried both obsolete paths through the registry. It returned zero errors and warnings. The eight skipped packages appeared at Display level.

## What worked and what remains open

- The final automation suite passed **18 of 18** with zero warnings or skips. The report, menu references, card inventory and graph exports are in `Saved/ProjectReview/Audit-20261222-021050`. The survey covered 117 Blueprint assets and 55 registered cards. The 55 IDs were unique. Every card had a name, description and texture. Some display names are reused for temporary variants.
- Adept Trapper spawned five traps despite its unfinished comment. Precious Jewels spawned ten gem piles. Parry granted two shield points. Glacial Heart granted one. See `Saved/ContinuitySecond/Run-20261222-020048-595` and `Run-20261222-015949-485`. The trap stun, shield durations, full shop acquisition flow and remaining card effects were outside these checks.
- The latest [playtest verification](Playtest-2026-12-22.md) records improvements to tutorial coins, death, route feedback and offline names. Keep those checks separate from the artifact payout. The [multiplayer guide](MultiplayerPlaytest.md) covers a live session. This review did not test a new Shipping package, external Steam peers or visual and audio quality.
