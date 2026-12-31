/* radio_voices_gen.h - written by tools/radio_lines.py from its list of spoken radio lines. Do not edit by hand.
 *
 * One row for each spoken radio line: its name (the clip is snd/rv_<name>.ogg), its voice (V_*), the pattern it
 * matches on the radio box (0x80+id starts a changeable part, 0x90+kind says what it matches) and the words that
 * are said (a <id> where the words found by the pattern go). radio_voice() in src/radio_voice.c does the work. */
#ifndef RADIO_VOICES_GEN_H
#define RADIO_VOICES_GEN_H

/* the voices: V_NORMAN you and your wingman, V_HFC the tower and the flights, V_LESSAC Magic (AWACS),
 * V_FUSION the ATIS (Deepgram Aura-2 electra, tools/make_atis_tts.py),
 * V_DG_COLE and V_DG_COLIN the wingman (Deepgram Aura-2 orion and odysseus, tools/make_radio_tts.py) */
enum { V_NORMAN, V_HFC, V_LESSAC, V_FUSION, V_DG_COLE, V_DG_COLIN, V_COUNT };

#define RV_LINES(X) \
    X("magic_clean", V_LESSAC, "Warthog 1, Magic, picture clean. No bandits.", "Warthog 1, Magic, picture clean. No bandits.") \
    X("magic_no_airfield", V_LESSAC, "Warthog 1, Magic, unable, no airfield on my scope.", "Warthog 1, Magic, unable, no airfield on my scope.") \
    X("magic_no_tanker", V_LESSAC, "Warthog 1, Magic, unable, no tanker for you on the ground.", "Warthog 1, Magic, unable, no tanker for you on the ground.") \
    X("magic_sam_moved", V_LESSAC, "Warthog, Magic. That SAM launcher just packed up and is moving. Look for it again.", "Warthog, Magic. That SAM launcher just packed up and is moving. Look for it again.") \
    X("magic_missile", V_LESSAC, "Missile launch! Break hard and get low, flares are going!", "Missile launch! Break hard and get low, flares are going!") \
    X("magic_cease", V_LESSAC, "Cease fire! Cease fire! You hit friendlies!", "Cease fire! Cease fire! You hit friendlies!") \
    X("magic_bunkers", V_LESSAC, "Your targeting pod has the bunkers now. Cleared to attack.", "Your targeting pod has the bunkers now. Cleared to attack.") \
    X("magic_bunkers_done", V_LESSAC, "Good effects on all three bunkers. Head home, Warthog.", "Good effects on all three bunkers. Head home, Warthog.") \
    X("magic_spot_done", V_LESSAC, "Great spotting, Warthog. That armour is finished. Head home.", "Great spotting, Warthog. That armour is finished. Head home.") \
    X("magic_missile_team", V_LESSAC, "Magic: a missile team was seen near the route, about halfway there. Marked on your HUD.", "Magic: a missile team was seen near the route, about halfway there. Marked on your HUD.") \
    X("magic_radar", V_LESSAC, "Magic: their radar can't see you below 100 metres. Stay low until you're ready to shoot.", "Magic: their radar can't see you below 100 metres. Stay low until you're ready to shoot.") \
    X("magic_launchers", V_LESSAC, "Your pod has the three launchers. Pop up, fire a Maverick, then get low again.", "Your pod has the three launchers. Pop up, fire a Maverick, then get low again.") \
    X("magic_sam_done", V_LESSAC, "SAM site destroyed! The sky is ours again over there. Head home, Warthog.", "SAM site destroyed! The sky is ours again over there. Head home, Warthog.") \
    X("magic_convoy_road", V_LESSAC, "You should see the convoy on the road now. Weapons free.", "You should see the convoy on the road now. Weapons free.") \
    X("magic_convoy_done", V_LESSAC, "That convoy isn't going anywhere. Good work, return to base.", "That convoy isn't going anywhere. Good work, return to base.") \
    X("magic_spot_armour", V_LESSAC, "Magic: the armour is somewhere past the SPOT marker. Our troops are at the green smoke.", "Magic: the armour is somewhere past the SPOT marker. Our troops are at the green smoke.") \
    X("magic_hawg_done", V_LESSAC, "Warthog, Magic. Hawg flight has finished the convoy area. Nothing more to do there. Return to base.", "Warthog, Magic. Hawg flight has finished the convoy area. Nothing more to do there. Return to base.") \
    X("jtac_standing", V_HFC, "Hammer standing by. Check in with me when you're close.", "Hammer standing by. Check in with me when you're close.") \
    X("jtac_contact", V_HFC, "Warthog, Hammer. Troops in contact, we need you overhead now.", "Warthog, Hammer. Troops in contact, we need you overhead now.") \
    X("jtac_green", V_HFC, "Friendly armour is marked with green smoke. Orange panels on the roofs.", "Friendly armour is marked with green smoke. Orange panels on the roofs.") \
    X("jtac_marking", V_HFC, "Marking the target with red smoke. From the red smoke, enemy armour. Cleared hot!", "Marking the target with red smoke. From the red smoke, enemy armour. Cleared hot!") \
    X("jtac_missile", V_HFC, "Missile launch! Break hard and get low, flares are going!", "Missile launch! Break hard and get low, flares are going!") \
    X("jtac_cease", V_HFC, "Cease fire! Cease fire! You hit friendlies!", "Cease fire! Cease fire! You hit friendlies!") \
    X("jtac_done", V_HFC, "All targets destroyed. Thanks Warthog, you saved us. Cleared to return to base.", "All targets destroyed. Thanks Warthog, you saved us. Cleared to return to base.") \
    X("shell_precontact", V_HFC, "Warthog 1, Shell 1, cleared to pre-contact. Boom is ready.", "Warthog 1, Shell 1, cleared to pre-contact. Boom is ready.") \
    X("shell_stabilized", V_HFC, "Stabilized. Hold there.", "Stabilized. Hold there.") \
    X("shell_contact", V_HFC, "Contact. Fuel flowing.", "Contact. Fuel flowing.") \
    X("shell_contact2", V_HFC, "Contact.", "Contact.") \
    X("shell_full", V_HFC, "Warthog 1, you're full. Disconnect. Cleared off, good hunting.", "Warthog 1, you're full. Disconnect. Cleared off, good hunting.") \
    X("shell_outside", V_HFC, "Disconnect. You went outside the limits.", "Disconnect. You went outside the limits.") \
    X("shell_movement", V_HFC, "Disconnect. Too much movement there.", "Disconnect. Too much movement there.") \
    X("wing_rejoin", V_DG_COLE, "Copy, rejoining on your right wing.", "Copy, rejoining on your right wing.") \
    X("wing_winch_stay", V_DG_COLE, "I'm Winchester, no rounds left. Staying with you.", "I'm Winchester, no rounds left. Staying with you.") \
    X("wing_no_targets", V_DG_COLE, "No targets in sight from here. Staying on your wing.", "No targets in sight from here. Staying on your wing.") \
    X("wing_eject", V_DG_COLE, "I'm hit bad, I can't hold it! Warthog 2 ejecting!", "I'm hit bad, I can't hold it! Warthog 2 ejecting!") \
    X("wing_home", V_DG_COLE, "Warthog 2 is hit, too much damage. Heading home.", "Warthog 2 is hit, too much damage. Heading home.") \
    X("wing_landing", V_DG_COLE, "Warthog 2, landing after you. Nice flying.", "Warthog 2, landing after you. Nice flying.") \
    X("wing_clear", V_DG_COLE, "Target area looks clear. Rejoining.", "Target area looks clear. Rejoining.") \
    X("wing_winch", V_DG_COLE, "Winchester, out of rounds. Rejoining.", "Winchester, out of rounds. Rejoining.") \
    X("lift_ready", V_HFC, "Warthog, Lift flight. Two helicopters loaded with troops. We go when you're with us.", "Warthog, Lift flight. Two helicopters loaded with troops. We go when you're with us.") \
    X("flares", V_HFC, "Missile! Missile! Flares, flares!", "Missile! Missile! Flares, flares!") \
    X("lift_hit_bad", V_HFC, "We're hit bad! Get those guns off us!", "We're hit bad! Get those guns off us!") \
    X("lift_taking_fire", V_HFC, "Taking fire! Taking fire!", "Taking fire! Taking fire!") \
    X("lift_lifting", V_HFC, "Lift flight lifting now. Stay ahead of us and clear the way, Warthog.", "Lift flight lifting now. Stay ahead of us and clear the way, Warthog.") \
    X("lift_lz_hot", V_HFC, "The LZ is hot! AA gun and missile teams. We'll hold short until you clear it.", "The LZ is hot! AA gun and missile teams. We'll hold short until you clear it.") \
    X("lift_going", V_HFC, "LZ looks clear. Lift flight going in.", "LZ looks clear. Lift flight going in.") \
    X("lift_touchdown", V_HFC, "Touchdown. Troops are out, go, go, go!", "Touchdown. Troops are out, go, go, go!") \
    X("lift_clear", V_HFC, "Lift flight is clear and heading home. Thanks for the cover, Warthog!", "Lift flight is clear and heading home. Thanks for the cover, Warthog!") \
    X("pilot_found", V_HFC, "They've found me! They've...", "They've found me! They've...") \
    X("jolly_onway", V_HFC, "Jolly 1 on the way. We'll hold short until you clear the area.", "Jolly 1 on the way. We'll hold short until you clear the area.") \
    X("jolly_going", V_HFC, "Area looks clear. Jolly going in for the pickup.", "Area looks clear. Jolly going in for the pickup.") \
    X("pilot_thanks", V_HFC, "We're clear. Thanks, Warthog, I owe you one!", "We're clear. Thanks, Warthog, I owe you one!") \
    X("hawg_ready", V_HFC, "Warthog, Hawg flight. Three jets with laser bombs, waiting on your marks.", "Warthog, Hawg flight. Three jets with laser bombs, waiting on your marks.") \
    X("hawg_eyes", V_HFC, "You have eyes on them? Put a rocket right on them and we'll bomb your smoke.", "You have eyes on them? Put a rocket right on them and we'll bomb your smoke.") \
    X("hawg_near_troops", V_HFC, "Negative! That smoke is right next to our troops. Mark again, further from them.", "Negative! That smoke is right next to our troops. Mark again, further from them.") \
    X("hawg_nothing", V_HFC, "Nothing near your smoke, Warthog. Put the rocket closer to the vehicles.", "Nothing near your smoke, Warthog. Put the rocket closer to the vehicles.") \
    X("anvil_welcome", V_HFC, "Warthog 1, Anvil. Welcome to the strip. Fuel and bombs are on the pad, help yourself.", "Warthog 1, Anvil. Welcome to the strip. Fuel and bombs are on the pad, help yourself.") \
    X("anvil_goodluck", V_HFC, "Warthog 1, Anvil. Good luck out there.", "Warthog 1, Anvil. Good luck out there.") \
    X("lion_fox", V_NORMAN, "Lion 11, Fox two!", "Lion 11, Fox two!") \
    X("lion_splash", V_NORMAN, "Lion 11, splash one MiG! We've got you covered, Warthog.", "Lion 11, splash one MiG! We've got you covered, Warthog.") \
    X("lion_splash2", V_NORMAN, "Lion 11, splash another one. Still with you, Warthog.", "Lion 11, splash another one. Still with you, Warthog.") \
    X("lion_overhead", V_NORMAN, "Lion 11 is overhead, Warthog. We have the high cover.", "Lion 11 is overhead, Warthog. We have the high cover.") \
    X("lion_bingo", V_NORMAN, "Lion 11, bingo fuel. Heading back to our patrol. Good luck, Warthog.", "Lion 11, bingo fuel. Heading back to our patrol. Good luck, Warthog.") \
    X("lion_unable", V_NORMAN, "Warthog 1, Lion 11, unable right now.", "Warthog 1, Lion 11, unable right now.") \
    X("nail_nothing", V_HFC, "Warthog 1, Nail 21, nothing moving within 12 km of you. Keep looking.", "Warthog 1, Nail 21, nothing moving within 12 km of you. Keep looking.") \
    X("mig_practice", V_LESSAC, "Two MiGs, dead ahead, 14 km and coming at you! Triangle to the AIM-9s.", "Two MiGs, dead ahead, 14 km and coming at you! Triangle to the A I M nines.") \
    X("mig_practice_helo", V_LESSAC, "Two MiGs, dead ahead, 14 km and hunting you! Get low, behind a hill. Your gunner can hit one that comes round low.", "Two MiGs, dead ahead, 14 km and hunting you! Get low, behind a hill. Your gunner can hit one that comes round low.") \
    X("mig_carrier", V_LESSAC, "Rhino, Magic. Kessar Pact MiGs are about. Past 12 km from the ship, expect company. Close in, it's quiet.", "Rhino, Magic. Kessar Pact MiGs are about. Past 12 km from the ship, expect company. Close in, it's quiet.") \
    X("mig_trailing", V_LESSAC, "That MiG is trailing smoke and running for home.", "That MiG is trailing smoke and running for home.") \
    X("mig_helo_trailing", V_LESSAC, "That helicopter is smoking and turning back.", "That helicopter is smoking and turning back.") \
    X("mig_spotted", V_LESSAC, "The MiGs have spotted you! Get lower and put a hill between you and them.", "The MiGs have spotted you! Get lower and put a hill between you and them.") \
    X("mig_bingo", V_LESSAC, "The MiGs are low on fuel and heading home.", "The MiGs are low on fuel and heading home.") \
    X("mig_helos_back", V_LESSAC, "The enemy helicopters are turning back.", "The enemy helicopters are turning back.") \
    X("tw_cancel", V_HFC, "Warthog 1, roger, guided approach cancelled. Report final.", "Warthog 1, roger, guided approach cancelled. Report final.") \
    X("tw_four_nogear", V_HFC, "Warthog 1, four miles. Check your gear is down.", "Warthog 1, four miles. Check your gear is down.") \
    X("tw_four_busy", V_HFC, "Warthog 1, four miles, continue. Traffic on the runway.", "Warthog 1, four miles, continue. Traffic on the runway.") \
    X("tw_decision", V_HFC, "Warthog 1, at decision height, runway dead ahead. Continue visual, cleared to land.", "Warthog 1, at decision height, runway dead ahead. Continue visual, cleared to land.") \
    X("tw_no_clearance", V_HFC, "Warthog 1, you're on the runway without clearance. Call ready for take-off.", "Warthog 1, you're on the runway without clearance. Call ready for take-off.") \
    X("tw_welcome", V_HFC, "Warthog 1, welcome home. Turn off at the next taxiway and taxi to parking.", "Warthog 1, welcome home. Turn off at the next taxiway and taxi to parking.") \
    X("tw_airborne", V_HFC, "Warthog 1, airborne. Contact Magic. Good hunting.", "Warthog 1, airborne. Contact Magic. Good hunting.") \
    X("tw_climbing", V_HFC, "Warthog 1, climbing out. Ask for another guided approach when you're ready.", "Warthog 1, climbing out. Ask for another guided approach when you're ready.") \
    X("tw_check_gear", V_HFC, "Warthog 1, check your gear is down.", "Warthog 1, check your gear is down.") \
    X("next_refuel", V_LESSAC, "Warthog 1, Refuel and load weapons from the pause menu, then take off and finish the job", "Warthog 1, Refuel and load weapons from the pause menu, then take off and finish the job.") \
    X("next_finish", V_LESSAC, "Warthog 1, Fly back to the \x80""\x91"" marker and finish the job", "Warthog 1, Fly back to the <0> marker and finish the job.") \
    X("next_rearm", V_LESSAC, "Warthog 1, Out of weapons: land at \x80""\x91"" (\x81""\x91"") to rearm", "Warthog 1, Out of weapons: land at <0> to rearm..") \
    X("next_fuel", V_LESSAC, "Warthog 1, Low on fuel: land at \x80""\x91"" (\x81""\x91"") or join the tanker", "Warthog 1, Low on fuel: land at <0>, or join the tanker..") \
    X("next_lift", V_LESSAC, "Warthog 1, Take off and fly to the LIFT marker to meet the helicopters", "Warthog 1, Take off and fly to the LIFT marker to meet the helicopters.") \
    X("next_hud", V_LESSAC, "Warthog 1, Take off and fly to the \x80""\x91"" marker on the HUD", "Warthog 1, Take off and fly to the <0> marker on the HUD.") \
    X("next_green", V_LESSAC, "Warthog 1, Look for the green smoke near the CAS marker", "Warthog 1, Look for the green smoke near the CAS marker.") \
    X("next_red", V_LESSAC, "Warthog 1, Attack the vehicles at the red smoke, not the green", "Warthog 1, Attack the vehicles at the red smoke, not the green.") \
    X("next_ahead", V_LESSAC, "Warthog 1, Fly ahead of the helicopters and clear the way to the LZ", "Warthog 1, Fly ahead of the helicopters and clear the way to the LZ.") \
    X("next_lz", V_LESSAC, "Warthog 1, Destroy the enemy at the LZ so the helicopters can land", "Warthog 1, Destroy the enemy at the LZ so the helicopters can land.") \
    X("next_cover", V_LESSAC, "Warthog 1, Cover the helicopters while they land", "Warthog 1, Cover the helicopters while they land.") \
    X("next_pilot", V_LESSAC, "Warthog 1, Protect the pilot at the orange smoke: stop the trucks coming that way", "Warthog 1, Protect the pilot at the orange smoke: stop the trucks coming that way.") \
    X("next_jolly", V_LESSAC, "Warthog 1, Cover Jolly 1 while it picks up the pilot", "Warthog 1, Cover Jolly 1 while it picks up the pilot.") \
    X("next_search", V_LESSAC, "Warthog 1, Search past the SPOT marker for Pact vehicles (fly within 2.5 km)", "Warthog 1, Search past the SPOT marker for Pact vehicles (fly within 2.5 km).") \
    X("next_mark", V_LESSAC, "Warthog 1, Mark the vehicles: fire a rocket so it lands within 300 m of them", "Warthog 1, Mark the vehicles: fire a rocket so it lands within 300 m of them.") \
    X("next_bombs", V_LESSAC, "Warthog 1, Bombs on the way. Mark the next group (\x80""\x91"" bomb run\x81""\x91"" left)", "Warthog 1, Bombs on the way. Mark the next group..") \
    X("next_last", V_LESSAC, "Warthog 1, That was Hawg flight's last bomb run: finish the rest with your gun and rockets", "Warthog 1, That was Hawg flight's last bomb run: finish the rest with your gun and rockets.") \
    X("next_aim", V_LESSAC, "Warthog 1, Check your aim: green smoke and orange panels are friendly", "Warthog 1, Check your aim: green smoke and orange panels are friendly.") \
    X("next_bunkers", V_LESSAC, "Warthog 1, Destroy the three bunkers (bombs work best)", "Warthog 1, Destroy the three bunkers (bombs work best).") \
    X("next_low", V_LESSAC, "Warthog 1, Fly low (under 100 m) toward the SAM marker", "Warthog 1, Fly low, under 100 meters, toward the Sam marker..") \
    X("next_sam", V_LESSAC, "Warthog 1, Destroy the three SAM launchers (lock with Square, fire with Circle)", "Warthog 1, Destroy the three Sam launchers..") \
    X("next_convoy", V_LESSAC, "Warthog 1, Destroy at least six vehicles in the convoy", "Warthog 1, Destroy at least six vehicles in the convoy.") \
    X("next_done", V_LESSAC, "Warthog 1, Mission done. Fly back to \x80""\x91"" and land", "Warthog 1, Mission done. Fly back to <0> and land.") \
    X("next_lost", V_LESSAC, "Warthog 1, Mission lost. Fly back to \x80""\x91"" and land", "Warthog 1, Mission lost. Fly back to <0> and land.") \
    X("you_start_tw", V_NORMAN, "\x80""\x93"", Warthog 1, request start-up.", "Tower, Warthog 1, request start up.") \
    X("you_taxi_tw", V_HFC, "\x80""\x93"", Warthog 1, ready to taxi.", "Tower, Warthog 1, ready to taxi.") \
    X("you_takeoff_tw", V_NORMAN, "\x80""\x93"", Warthog 1, ready for take-off.", "Tower, Warthog 1, ready for takeoff.") \
    X("you_inbound_tw", V_HFC, "\x80""\x93"", Warthog 1, inbound for landing.", "Tower, Warthog 1, inbound for landing.") \
    X("you_guided_tw", V_NORMAN, "\x80""\x93"", Warthog 1, request a guided approach.", "Tower, Warthog 1, request a guided approach.") \
    X("you_guided_cancel_tw", V_HFC, "\x80""\x93"", Warthog 1, cancel the guided approach, I'll land visually.", "Tower, Warthog 1, cancel the guided approach, I'll land visually.") \
    X("you_again_tw", V_NORMAN, "\x80""\x93"", Warthog 1, say again your last.", "Tower, Warthog 1, say again your last.") \
    X("you_next_tw", V_HFC, "\x80""\x93"", Warthog 1, what's next?", "Tower, Warthog 1, what's next?") \
    X("magic_bandit1", V_LESSAC, "Warthog 1, Magic, one bandit, bearing \x80""\x90"", \x81""\x91"", angels \x82""\x90"", \x83""\x91"".", "Warthog 1, Magic, one bandit, bearing <0>, <1>, angels <2>, <3>.") \
    X("magic_bandits", V_LESSAC, "Warthog 1, Magic, \x80""\x90"" bandits, nearest bearing \x81""\x90"", \x82""\x91"", angels \x83""\x90"", \x84""\x91"".", "Warthog 1, Magic, <0> bandits, nearest bearing <1>, <2>, angels <3>, <4>.") \
    X("magic_strip_dir", V_LESSAC, "Warthog 1, Magic, \x80""\x91"" is bearing \x81""\x90"" for \x82""\x91"". Dirt runway \x83""\x91"".", "Warthog 1, Magic, <0> is bearing <1> for <2>. Dirt runway <3>.") \
    X("magic_tanker", V_LESSAC, "Warthog 1, Magic, \x80""\x91"" is bearing \x81""\x90"" for \x82""\x91"", angels \x83""\x90"". Join on the boom.", "Warthog 1, Magic, <0> is bearing <1> for <2>, angels <3>. Join on the boom.") \
    X("magic_home", V_LESSAC, "Warthog 1, Magic, \x80""\x91"" is bearing \x81""\x90"" for \x82""\x91"".", "Warthog 1, Magic, <0> is bearing <1> for <2>.") \
    X("magic_grid", V_LESSAC, "Warthog 1, Magic, target area grid \x80""\x91"", bearing \x81""\x90"" for \x82""\x91"".", "Warthog 1, Magic, target area grid <0>, bearing <1> for <2>.") \
    X("magic_closed", V_LESSAC, "Warthog 1, Magic, negative, \x80""\x91"" is closed.", "Warthog 1, Magic, negative, <0> is closed.") \
    X("magic_winchester", V_LESSAC, "Warthog 1, Magic, copy Winchester. \x80""\x91"" is open, \x81""\x91"". Land there to rearm.", "Warthog 1, Magic, copy Winchester. <0> is open, <1>. Land there to rearm.") \
    X("magic_bingo", V_LESSAC, "Warthog 1, Magic, copy bingo fuel. \x80""\x91"" is \x81""\x91"", or call for the tanker.", "Warthog 1, Magic, copy bingo fuel. <0> is <1>, or call for the tanker.") \
    X("magic_lion", V_LESSAC, "Lion 11, two Hornets, \x80""\x91"", bearing \x81""\x90"" for \x82""\x91"", angels \x83""\x90"".", "Lion 11, two Hornets, <0>, bearing <1> for <2>, angels <3>.") \
    X("magic_nail", V_LESSAC, "Nail 21, a Bronco spotter over the front, bearing \x80""\x90"" for \x81""\x91"".", "Nail 21, a Bronco spotter over the front, bearing <0> for <1>.") \
    X("magic_dustoff", V_LESSAC, "Dustoff 1, \x80""\x91"", bearing \x81""\x90"" for \x82""\x91"". Herky 61 and Magic are behind the base.", "Dustoff 1, <0>, bearing <1> for <2>. Herky 61 and Magic are behind the base.") \
    X("magic_hq", V_LESSAC, "Warthog, Magic. Bunkers at grid \x80""\x91"". Expect AA guns. Good hunting.", "Warthog, Magic. Bunkers at grid <0>. Expect A A guns. Good hunting.") \
    X("magic_sam", V_LESSAC, "Warthog, Magic. SAM site active near grid \x80""\x91"". Come in low, under its radar.", "Warthog, Magic. SAM site active near grid <0>. Come in low, under its radar.") \
    X("magic_csar", V_LESSAC, "Warthog, Magic. \x80""\x91"" is down near grid \x81""\x91"". Jolly 1 is ready to go in.", "Warthog, Magic. <0> is down near grid <1>. Jolly 1 is ready to go in.") \
    X("magic_convoy", V_LESSAC, "Warthog, Magic. Convoy on the move near grid \x80""\x91"", eight vehicles.", "Warthog, Magic. Convoy on the move near grid <0>, eight vehicles.") \
    X("magic_mig_helo2", V_LESSAC, "\x80""\x93"", Magic. Two bandits, MiGs, \x81""\x91"" of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.", "<0>, Magic. Two bandits, MiGs, <1> of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.") \
    X("magic_mig_helo1", V_LESSAC, "\x80""\x93"", Magic. A bandit, a MiG, \x81""\x91"" of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.", "<0>, Magic. A bandit, a MiG, <1> of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.") \
    X("magic_mig_fast2", V_LESSAC, "\x80""\x93"", Magic. Two bandits, MiGs, \x81""\x91"" of you, 22 km and closing fast! Choose your AIM-9s.", "<0>, Magic. Two bandits, MiGs, <1> of you, 22 km and closing fast! Choose your A I M nines.") \
    X("magic_mig_fast1", V_LESSAC, "\x80""\x93"", Magic. A bandit, a MiG, \x81""\x91"" of you, 22 km and closing fast! Choose your AIM-9s.", "<0>, Magic. A bandit, a MiG, <1> of you, 22 km and closing fast! Choose your A I M nines.") \
    X("magic_helos_you2", V_LESSAC, "\x80""\x93"", Magic. Two enemy attack helicopters, low, coming in from the \x81""\x91"" toward \x82""\x91"". Weapons free your gunner; his 30 mm will take them.", "<0>, Magic. Two enemy attack helicopters, low, coming in from the <1> toward <2>. Weapons free your gunner; his 30 millimeter will take them.") \
    X("magic_helos_you1", V_LESSAC, "\x80""\x93"", Magic. An enemy attack helicopter, low, coming in from the \x81""\x91"" toward \x82""\x91"". Weapons free your gunner; his 30 mm will take it.", "<0>, Magic. An enemy attack helicopter, low, coming in from the <1> toward <2>. Weapons free your gunner; his 30 millimeter will take it.") \
    X("magic_helos2", V_LESSAC, "Warthog, Magic. Two enemy attack helicopters, low, coming in from the \x80""\x91"" toward \x81""\x91"". Your gun or AIM-9s will take them.", "Warthog, Magic. Two enemy attack helicopters, low, coming in from the <0> toward <1>. Your gun or A I M nines will take them.") \
    X("magic_helos1", V_LESSAC, "Warthog, Magic. An enemy attack helicopter, low, coming in from the \x80""\x91"" toward \x81""\x91"". Your gun or AIM-9s will take it.", "Warthog, Magic. An enemy attack helicopter, low, coming in from the <0> toward <1>. Your gun or A I M nines will take it.") \
    X("magic_fob_trucks", V_LESSAC, "Magic: Pact trucks are closing on \x80""\x91"". Hurry, Warthog.", "Magic: Pact trucks are closing on <0>. Hurry, Warthog.") \
    X("magic_lost", V_LESSAC, "Magic: \x80""\x91"". Nothing more to do there, Warthog. Return to base.", "Magic: <0>.") \
    X("jtac_tanks", V_HFC, "Enemy tanks are about 600 metres \x80""\x91"" of the green smoke.", "Enemy tanks are about 600 metres <0> of the green smoke.") \
    X("jtac_still", V_HFC, "Hammer: targets are still \x80""\x91"" of the green smoke, 600 metres. Cleared hot.", "Hammer: targets are still <0> of the green smoke, 600 metres. Cleared hot.") \
    X("jtac_good0", V_HFC, "Good hits! \x80""\x90"" left.", "Good hits! <0> left.") \
    X("jtac_good1", V_HFC, "Shack! Target destroyed. \x80""\x90"" left.", "Shack! Target destroyed. <0> left.") \
    X("jtac_good2", V_HFC, "Good effects. Keep it coming. \x80""\x90"" left.", "Good effects. Keep it coming. <0> left.") \
    X("jtac_good3", V_HFC, "That one's burning. Nice work. \x80""\x90"" left.", "That one's burning. Nice work. <0> left.") \
    X("wing_up", V_DG_COLIN, "Warthog 2, \x80""\x91"", is up, joining on your right wing. Tap WING to send me after targets.", "Warthog 2, <0>, is up, joining on your right wing. Tap wing to send me after targets.") \
    X("wing_winchester", V_DG_COLE, "Winchester, no rounds left, \x80""\x91"". \x81""\x90"" kill\x82""\x91"" so far.", "Winchester, no rounds left, <0>. <1> kill<2> so far.") \
    X("wing_rounds", V_DG_COLE, "\x80""\x90"" rounds left, \x81""\x91"". \x82""\x90"" kill\x83""\x91"" so far.", "<0> rounds left, <1>. <2> kill<3> so far.") \
    X("wing_going", V_DG_COLE, "Copy, going after the \x80""\x91"". Covering you.", "Copy, going after the <0>. Covering you.") \
    X("wing_hit", V_DG_COLE, "Warthog 2, I'm hit by \x80""\x91"", still flying.", "Warthog 2, I'm hit by <0>, still flying.") \
    X("wing_next", V_DG_COLIN, "Next, the \x80""\x91"".", "Next, the <0>.") \
    X("lift_down", V_HFC, "\x80""\x91"" is down! \x80""\x91"" is down!", "<0> is down! <0> is down!") \
    X("lift_holding", V_HFC, "Lift is holding short. The LZ is still hot, \x80""\x90"" left down there.", "Lift is holding short. The LZ is still hot, <0> left down there.") \
    X("pilot_smoke", V_HFC, "Warthog, \x80""\x91""! Orange smoke is me. Trucks coming from the \x81""\x91""!", "Warthog, <0>! Orange smoke is me. Trucks coming from the <1>!") \
    X("jolly_holding", V_HFC, "Jolly holding short. Too hot to go in, \x80""\x90"" enemy near the pilot.", "Jolly holding short. Too hot to go in, <0> enemy near the pilot.") \
    X("jolly_onboard", V_HFC, "\x80""\x91"" is on board! Jolly heading home.", "<0> is on board! Jolly heading home.") \
    X("hawg_hot", V_HFC, "\x80""\x91"" has your smoke. Target is right on it. In hot!", "<0> has your smoke. Target is right on it. In hot!") \
    X("hawg_hot_away", V_HFC, "\x80""\x91"" has your smoke. Target \x81""\x91"" of it. In hot!", "<0> has your smoke. Target <1> of it. In hot!") \
    X("lion_cover", V_NORMAN, "Warthog 1, Lion 11, two Hornets on the way, \x80""\x91"" out. We'll keep the MiGs off you for a few minutes.", "Warthog 1, Lion 11, two Hornets on the way, <0> out. We'll keep the MiGs off you for a few minutes.") \
    X("nail_smoke", V_HFC, "Warthog 1, Nail 21, smoke is down! \x80""\x91"" at the white smoke, bearing \x81""\x90"" for \x82""\x91"" from you. It's marked.", "Warthog 1, Nail 21, smoke is down! <0> at the white smoke, bearing <1> for <2> from you. It's marked.") \
    X("mig_raid", V_LESSAC, "\x80""\x93"", Magic. \x81""\x91"", \x82""\x91"" of you, 24 km, hot! Select AIM-9.", "<0>, Magic. <1>, <2> of you, 24 km, hot! Select A I M nine.") \
    X("mig_helo_down", V_LESSAC, "Enemy helicopter down! Good kill, \x80""\x93"".", "Enemy helicopter down! Good kill, <0>.") \
    X("mig_splash", V_LESSAC, "Splash one MiG! Good kill, \x80""\x93"".", "Splash one MiG! Good kill, <0>.") \
    X("mig_splash2", V_LESSAC, "Splash another MiG! Good shooting, \x80""\x93"".", "Splash another MiG! Good shooting, <0>.") \
    X("tw_start", V_HFC, "Warthog 1, \x80""\x91"", start-up approved, \x81""\x91"".", "Warthog 1, <0>, start-up approved, <1>.") \
    X("tw_taxi", V_HFC, "Warthog 1, taxi to runway \x80""\x91"" and hold short. \x81""\x91"" is \x82""\x91"".", "Warthog 1, taxi to runway <0> and hold short. <1> is <2>.") \
    X("tw_taxi_ready", V_HFC, "Warthog 1, taxi to runway \x80""\x91"" and hold short. Call when ready.", "Warthog 1, taxi to runway <0> and hold short. Call when ready.") \
    X("tw_takeoff", V_HFC, "Warthog 1, \x80""\x91"", runway \x81""\x91"", cleared for take-off. Good hunting.", "Warthog 1, <0>, runway <1>, cleared for takeoff. Good hunting.") \
    X("tw_hold", V_HFC, "Warthog 1, hold short runway \x80""\x91"", \x81""\x91"" is \x82""\x91"". I'll call you.", "Warthog 1, hold short runway <0>, <1> is <2>. I'll call you.") \
    X("tw_lineup", V_HFC, "Warthog 1, line up on runway \x80""\x91"" and wait. \x81""\x91"".", "Warthog 1, line up on runway <0> and wait. <1>.") \
    X("tw_inbound", V_HFC, "Warthog 1, you're \x80""\x91"" \x81""\x91"" of the field. Runway \x82""\x91"", \x83""\x91"". Gear down and report final.", "Warthog 1, you're <0> <1> of the field. Runway <2>, <3>. Gear down and report final.") \
    X("tw_weather", V_HFC, "Warthog 1, \x80""\x91"". Ask for a guided approach and I'll talk you down.", "Warthog 1, <0>. Ask for a guided approach and I'll talk you down.") \
    X("tw_radar", V_HFC, "Warthog 1, radar contact. Guided approach to runway \x80""\x91"", I'll talk you down.", "Warthog 1, radar contact. Guided approach to runway <0>, I'll talk you down.") \
    X("tw_mayday", V_HFC, "Warthog 1, roger your mayday. Runway \x80""\x91"" is yours, \x81""\x91"". Fire crews are standing by.", "Warthog 1, roger your mayday. Runway <0> is yours, <1>. Fire crews are standing by.") \
    X("tw_four_cleared", V_HFC, "Warthog 1, four miles, gear down. Runway \x80""\x91"", \x81""\x91"", cleared to land.", "Warthog 1, four miles, gear down. Runway <0>, <1>, cleared to land.") \
    X("tw_land", V_HFC, "Warthog 1, runway \x80""\x91"", \x81""\x91"", cleared to land.", "Warthog 1, runway <0>, <1>, cleared to land.") \
    X("tw_lineup_go", V_HFC, "Warthog 1, runway \x80""\x91"", \x81""\x91"", line up, cleared for take-off.", "Warthog 1, runway <0>, <1>, line up, cleared for takeoff.") \
    X("tw_takeoff_clear", V_HFC, "Warthog 1, runway \x80""\x91"", cleared for take-off.", "Warthog 1, runway <0>, cleared for takeoff.") \
    X("tw_continue", V_HFC, "Warthog 1, continue. \x80""\x91"" is on the runway.", "Warthog 1, continue. <0> is on the runway.") \
    X("tw_traffic_push", V_HFC, "\x80""\x93"", push-back approved.", "<0>, push back approved.") \
    X("tw_traffic_takeoff", V_HFC, "\x80""\x93"", runway \x81""\x91"", cleared for take-off.", "<0>, runway <1>, cleared for takeoff.") \
    X("tw_traffic_land", V_HFC, "\x80""\x93"", runway \x81""\x91"", cleared to land.", "<0>, runway <1>, cleared to land.") \
    X("tw_traffic_go", V_HFC, "\x80""\x93"", go around, the runway is occupied.", "<0>, go around, the runway is occupied.") \
    X("tw_go_busy", V_HFC, "Warthog 1, go around! The runway is busy. Climb runway heading to \x80""\x91"".", "Warthog 1, go around! The runway is busy. Climb runway heading to <0>.") \
    X("tw_go_gear", V_HFC, "Warthog 1, go around! Your gear is up! Climb runway heading to \x80""\x91"".", "Warthog 1, go around! Your gear is up! Climb runway heading to <0>.") \
    X("tw_talk", V_HFC, "Warthog 1, \x80""\x91"". \x81""\x91"". \x82""\x91"".", "Warthog 1, <0>. <1>. <2>.") \

#define RV_COUNT 187

#endif
