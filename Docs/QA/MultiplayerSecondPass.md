# Multiplayer audit, second pass

December 8, 2026 | MulliganKeep | Unreal Engine 5.5 | Kaladin

## Remediation status

The observations below are the baseline from before the fixes. Keep the release on hold until the new build passes the checks in this section. A source change alone does not close a finding.

**Local checks passed. Keep the release on hold for live Steam and packaged testing.** The Editor module and Win64 Shipping executable compiled and linked. The Shipping check did not cook, stage or package the game. The shop widget compiled and its exported graph routes both currencies through RequestPurchase, selection through ChooseReward and panel closure through CloseShop. The original asset is backed up in `Saved/ShopTransactionQA/WBP_Shop.before`. The staging commandlet reported 35 USD plugin warnings and one SSL warning. The player Blueprint compiled in the earlier pass.

### Regression evidence

These runs used temporary profiles in separate headless Unreal processes on loopback with Steam disabled and 80 ms configured packet lag. Run numbers below refer to `Saved/ContinuitySecond/Run-20261208-*` unless specified.

| Run | Observed result |
| --- | --- |
| 151548-184 | A direct dungeon join preserved 723 banked coins after a zero-loot settlement, another save and a cold lobby launch. Dungeon entry reset the 19 gems as intended. |
| 151548-818 | A guest with a checkpoint lost all incoming traffic. The guest returned to the menu and rejoined the original host under the same identity. The single settlement paid 6 and 5 coins from 11. |
| 151604-001 | The first White Noise fixture found a stale deck on direct join. Saving a hub preset now refreshes the travel deck at the same time. |
| 152017-949 | The test terminated the listen host after a valid backup. The guest stayed at the main menu without creating a replacement host or showing a settlement. |
| 152020-428 | Both peers saw the guest's 723 coins and 19 gems in the lobby. Entering the dungeon reset gems. A team pickup of 10 coins and 6 gems paid the guest 5 and 3. A fresh process read 728 coins and 3 gems. |
| 152100-873 | Zoomies raised each owner's movement speed from 450 to 585 with a 1.3 multiplier on both peers. An unregistered White Noise remained in hand and granted no block. |
| 152124-311 | Only the successor was present at first pickup. The successor retained three disturbance blocks. The returning teammate and successor each received 10 of the 20 coins. |
| 152135-460 | A dead guest received zero from a 10-coin, 6-gem collection. A cold launch recovered 723 coins and zero gems. |
| 152235-713 | A returning guest saw 733 coins and 6 gems in the run while the disk balance stayed at 723 and 0. Settlement, resave and cold launch all gave 728 and 3. |
| 152416-633 | Immediately before and after handoff the team had three blocks, three instability and zero disturbance, noise and alert. One disturbance consumed one block on both peers, with zero disturbance remaining. The returning player again received half of 20 coins. |
| 152706-933 and 152840-143 | On a direct join the saved White Noise appeared in the opening hand or the draw pile. Both paths granted one block for the guest and a second for the host. Both peers agreed. |
| 152922-928 | With draws and plays both dispatched through the game thread, Zoomies raised walk speed to 585 on both peers. The host rejected the unregistered White Noise draw and play. The card stayed in the guest's hand. Actual displacement and expiry still need a playtest. |
| ShopTransactionQA 152809-188 | Scripted clicks on the shop widgets exercised preview, cancellation, repeat preview and double selection with 80 ms lag. Both players received one card per purchase. The first save held 500 coins and 91 gems, the next held 450 and 91. A full inventory left the gem balance unchanged. |
| ShopTransactionQA 153025-399 | The final Editor build repeated the purchases and denied all three exhausted tiers at 8, 16 and 24 gems. With one free slot both offers showed the same eligible card. Filling that slot before confirmation granted nothing and charged neither player. Both retained 91 gems on the server. |

For repeat tests, dispatch card draws, plays and shop option clicks using deferred game commands. Direct Python calls can force a server RPC to execute on the guest under the editor's script guard. This caused the earlier false negatives on drawn White Noise and guest purchase confirmation. The successful runs recorded the server receiving each action.

The headless MulliganKeep suite passed 16 of 16 checks twice, including Blueprint authority, session retry, checkpoint framing and repeat wallet receipts. See `Saved/LocalProgressionQA/SecondResumeFinal/Report/index.json`. Build logs are in `Saved/RunEndQA/Editor-ResumeDiagnostics.log` and `Saved/ContinuitySecond/ShippingLink.log`.

| Area | Change under test | Pass condition |
| --- | --- | --- |
| Guest saves | Apply only the earned share to the local profile and store a receipt keyed to the run. Open the lobby wallet once. | Reopen the save in a fresh process. A dead guest and a zero-loot guest both retain 723 banked coins. Replaying a positive receipt leaves the balance unchanged. |
| Host loss | Require a confirmed host shutdown for automatic handoff. Decline migration of restricted Steam rooms. | A planned public handoff keeps one authority. A crash or one-way packet loss sends stranded guests safely to the menu. The isolated guest cannot settle a second run. |
| Player actions | Resolve registered guest card plays on the server. Calculate landing and sprint noise there. Restrict class changes during a run and remove direct guest item and escape requests. | Both roles see the same block count and movement speed. An unregistered card grants nothing. Ordinary key, artifact and escape interactions still work. |
| Shop | Preview an approved offer, then confirm the selection and charge once. | Full inventory leaves the wallet intact and explains the rejection. A valid selection under lag grants one reward for one debit. |
| Recovery | Keep returning seats through reward lock, defer settlement for returning survivors, preserve team meters and timed dampening, and limit empty seat history. | With three original players and a planned departure before the first pickup, collecting 20 coins before the other survivor returns must pay 10 each. Retain all three seeded blocks. |
| Session feedback | Limit stale backups and stalled session operations, refresh room metadata, and time out failure messages. | Verify cancellation, retry, lobby labels, notification dismissal and invite visibility on live Steam before release. |

The local profile still supplies the starting balance and deck. This design cannot establish ownership independently of a modified save. A crash can also end a run. Without an independent authority, a silent peer cannot prove that the original host stopped.

## Original audit

**Release decision: hold multiplayer release.** Protect guest saves first. The previous wallet checks initialized the guest balance on the server. This pass started with a real saved balance on the guest and a fresh host.

The original SteamSockets class mismatch is fixed in the working tree. Both the game driver and connection use SteamSockets, with IP as fallback. Fresh processes reported `/Script/SteamSockets.SteamSocketsNetConnection` from the merged engine configuration. These games used IP with Steam disabled. A clean cook, live Steam connectivity and invite privacy are still unverified.

## Reproduced in separate game processes

| Priority | Finding and evidence | Required regression check |
| --- | --- | --- |
| Critical 1 | **A guest can lose their saved bank.** A disposable guest saved 723 coins and 19 gems. Joining a fresh lobby produced 0/0 on the pawn while the disk save still read 723/19. After both players entered the ready chamber, the save read 0/0 by dungeon arrival. Direct dungeon join also erased the saved bank when the host ended a no-loot run. Gems normally reset on departure. Losing banked coins is the defect. | Keep the guest's proven pre-run bank separate from replicated run totals. Block writes while the starting balance is unresolved. Apply a settlement once per run. Repeat both routes with an existing profile, a death, a rejoin and a cold relaunch. Zero earnings must preserve all 723 coins. |
| Critical 2 | **Two hosts can finish the same run.** I dropped only incoming traffic on the sole guest. The original host stayed alive. The guest timed out and restored a separate authoritative dungeon. Both independently accepted End Run and showed totals of 11 coins and 7 gems. Individual awards were 6/4 and 5/3. This proves competing authorities, not double payment to one account. | Distinguish explicit handoff from uncertain timeout. Require proof of succession before committing rewards, otherwise reconnect or safely suspend. Test one-way loss, a real crash and restoration of connectivity. Exactly one authority may settle. |
| High 1 | **White Noise is spent without granting the guest's block.** Guest play left the server block at 0. Unreal reported no owning connection for Server_UpdateDisturbanceBlock. Identical host play increased it to 1. | Route play through an owned actor, validate and apply once on the server, then reconcile the hand. Verify White Noise, Cloaked, Soundproofing and Doom in both roles. Only White Noise was reproduced here. |
| High 2 | **Zoomies is spent without speeding up a guest.** The guest played an available card and lost it from the hand. Both processes showed 450 speed and a 1.0 multiplier for that player. Host play produced 585 and 1.3 on authority. | Apply the effect on authority and recalculate movement from replicated effects and sprint state. Compare actual displacement, speed, effect expiry and noise on both sides. Repeat for shield, heal and curse effects. |
| High 3 | **An exhausted inventory can yield an empty paid pack.** With ordinary inventory, all three gem pack tiers produced card options. After filling the test inventory to its limits, every option at 8, 16 and 24 gems was empty and returned zero gems. The 8-gem debit still changed the server balance from 99 to 91. The test exercised the option generator and network debit, not a physical UI click. | Verify there is a valid reward before charging. Disable unavailable packs with an explanation, or guarantee a defined fallback. Test both full and partially exhausted rarities. |

## Additional migration failures

**High 4. An original teammate can be locked out of the payout during recovery.** Three players started on floor 1 before any earnings. The host left. While only the successor was present, the test credited 20 coins through the gameplay collection function. The original teammate reconnected automatically about four seconds after takeover with the same account ID. The game showed the late-arrival notice and paid 20 to the replacement host and zero to the returning teammate. The 30-second grace in RunRoster.cpp protects against a premature wipe, but LockRunRoster at line 201 only recognizes currently bound pawns. Preserve the expected survivors until the grace period resolves. Repeat with the first loot before and after reconnection. Neither player should be classified as a newcomer.

**High 5. Team protection is missing from the checkpoint.** The test seeded three disturbance blocks on the original host and observed zero after takeover. DungeonCheckpoint.cpp lines 209–212 and 367–368 serialize disturbance and instability but omit the block count, noise and alert. The test did not sample the block count immediately before shutdown, so confirm the exact number lost with a controlled replay. Check that the next disturbance consumes exactly one retained block. Separately test card effect durations and the collision and navigation state of previously broken bridges and rubble.

## Where to start in the project

- **Profile integrity** — `PSPlayerState.cpp` restores only a guest's deck at line 368 and reads the pawn's bank at 324. `PSPlayerStateRunRewards.cpp` applies absolute balances and saves at settlement. Trace the separate departure write as well. The exact first write on the lobby route still needs instrumentation.
- **Host authority** — `HostMigrationSubsystem.cpp` requires a second witness only when the peer count exceeds one, around line 471. In a two-player game local silence alone cannot establish that the other machine stopped.
- **Cards** — `CardHolder.cpp` removes the played card locally. `ProjectSneakGameStateBase.cpp` lines 216–253 issue guest requests on the shared game state. The speed callbacks in `ProjectSneakCharacter.cpp` recalculate speed differently from ApplyRunSpeed and are registered on authority.
- **Shop** — `ShopSystem.cpp` filters owned or incompatible cards and permits null, zero-value options. `InteractionAuthority.cpp` validates prices separately from reward generation.

## Risks identified by source review

These are code findings. The runtime tests above do not demonstrate exploitation or Steam behavior.

| Priority | Risk | Fix and acceptance check |
| --- | --- | --- |
| Critical candidate | The current BP_Player server item events accept an actor class and the escape event directly broadcasts escape. The normal distance check protects a different entry point. The exported graph shows no matching card-spend or artifact check on these paths. | Resolve item types from a server-approved card play. Require an authorized carrier and valid phase for escape. A repeated action or player with no matching item must leave pickup counts and escape unchanged. |
| High | A guest can request signed changes to shared alert, request a bounded dampening effect without server proof of card use, or request a class switch mid-run. See ProjectSneakCharacter.cpp around lines 128, 475 and 526. | Tie each change to an allowed server action and game phase. Validate the resulting class, deck, alert and remaining effect duration. |
| High | Pack rewards and payment are separate. The widget can generate options before a server approval. Price checks alone do not identify a duplicate transaction. | Make purchase, reward selection and debit one server-confirmed transaction. Repeat a purchase under lag and confirm a single charge and grant. |
| High | After explicit Steam host shutdown, the replacement can advertise a previously hidden room. The old settings omit privacy while PSGameInstance_AdvSessions.cpp line 526 forces advertising. An empty region-limited Steam search also cannot prove the previous host has gone. | Restore all access restrictions or stop recovery safely. Use separate regions, an invited party and an unrelated account. Confirm the private room stays private after handoff and a healthy original host remains authoritative. |
| High | A lost Steam session update callback can leave publication blocked while the player sees recovery success. A failed asynchronous join or create can stay pending until the recovery deadline and interrupt a subsequent manual join. | Bound publication retries, wait for actual readiness, and cancel old recovery attempts on manual travel. Simulate missing callbacks and joining a different room immediately. |
| Medium | Failure feedback can remain visible because Display resets the timeout just assigned by Fail. Recovered dungeon rooms can retain a stale map label after lobby return. | Set the deadline after displaying the notice and update the map label with session state. Verify dismissal and lobby browser metadata. |
| Medium | More than 128 retained player identities can stop new checkpoints. The last good checkpoint has no age limit. | Prune ineligible empty history and track the last successful capture. Verify an old checkpoint is never presented as current. |

## Scope and evidence

Seven scenarios ran in separate headless UE 5.5 game processes on Windows loopback with disposable user directories, Steam disabled and 80 ms configured packet lag. No production saves, gameplay code or assets were changed in this pass. Tests used scripted setup, real networked game functions, the pause menu End Run control and the card component. No production Steam sessions, remote computers or packaged executable were exercised. No crash occurred in the completed scenarios. These checks do not establish that the game is crash-free.

For a positive control, a three-player run survived two successive planned departures. The first successor preserved the guest's health and balances. The last remaining player became host after the second departure. That player had joined after reward lock and correctly received zero. This differs from High 4, where the returning teammate was present before the first loot.

The local evidence directory is `Saved/ContinuitySecond`. Each completed run contains Results.json and per-process logs.

| Run | Scenario |
| --- | --- |
| Run-20261208-143633-627 | Incoming traffic lost on guest only, two independent settlements |
| Run-20261208-143636-899 | Two successive planned takeovers and genuine late arrival |
| Run-20261208-143845-223 | Direct dungeon wallet overwrite and White Noise comparison |
| Run-20261208-143917-183 | Zoomies host and guest comparison |
| Run-20261208-143946-752 | Saved balance through lobby, ready chamber, dungeon and settlement |
| Run-20261208-144034-362 | Full inventory, reward options and 8-gem debit |
| Run-20261208-144051-879 | First-loot race, team protection and reward summaries |

Priority order for fixes is saved balances, single settlement authority, server-approved card and objective actions, returning-player eligibility, checkpoint completeness, shop transactions, then Steam privacy and retry behavior before external testing.
