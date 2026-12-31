#!/usr/bin/env python3
"""The spoken radio lines: every sentence the game says on the radio, the voice that says it and the text sent to the voice.

    python3 tools/radio_lines.py            writes src/radio_voices_gen.h (the table the game plays from)
    python3 tools/radio_lines.py --say      prints "name|voice|what is spoken" for tools/make_radio_tts.py

Voices:   norman   en_US-norman-medium      you (Warthog 1) and your wingman (Warthog 2)
          hfc      en_US-hfc_male-medium    you (alternating with norman), the tower, the tanker, JTAC, the flights
          lessac   en_US-lessac-medium      Magic, the AWACS
          fusion   Deepgram aura-2-electra-en  the ATIS on the ground (tools/make_atis_tts.py, needs DEEPGRAM_API_KEY)

A line has two texts: the pattern, matched against the words on the radio box, and the spoken text, sent to
the voice. Changeable parts are written in braces: in the pattern {0:digit} is a number, {0:dir} a compass word
(north, north-east ...), {0:any} any words, {0:name} a callsign; in the spoken text {0} is where the words
found by the pattern go (the game fills them in). The game's matcher is radio_voice() in src/radio_voice.c.
The list is tried in order, so the new lines must go BEFORE the more general old ones that would also fit."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
VOICES = ["norman", "hfc", "lessac", "fusion", "dg_cole", "dg_colin"]
KIND = {"digit": 0x90, "any": 0x91, "dir": 0x92, "name": 0x93}

LINES = []   # (name, voice, pattern, spoken)


def add(name, voice, pattern, spoken=None):
    assert voice in VOICES, (name, voice)
    assert not any(l[0] == name for l in LINES), name
    LINES.append((name, voice, pattern, pattern if spoken is None else spoken))


def build():
    a = add
    N, H, L, F, D, DC = "norman", "hfc", "lessac", "fusion", "dg_cole", "dg_colin"
    # ---- Magic (AWACS): lessac
    a("magic_clean", L, "Warthog 1, Magic, picture clean. No bandits.")
    a("magic_no_airfield", L, "Warthog 1, Magic, unable, no airfield on my scope.")
    a("magic_no_tanker", L, "Warthog 1, Magic, unable, no tanker for you on the ground.")
    a("magic_sam_moved", L, "Warthog, Magic. That SAM launcher just packed up and is moving. Look for it again.")
    a("magic_missile", L, "Missile launch! Break hard and get low, flares are going!")
    a("magic_cease", L, "Cease fire! Cease fire! You hit friendlies!")
    a("magic_bunkers", L, "Your targeting pod has the bunkers now. Cleared to attack.")
    a("magic_bunkers_done", L, "Good effects on all three bunkers. Head home, Warthog.")
    a("magic_spot_done", L, "Great spotting, Warthog. That armour is finished. Head home.")
    a("magic_missile_team", L, "Magic: a missile team was seen near the route, about halfway there. Marked on your HUD.")
    a("magic_radar", L, "Magic: their radar can't see you below 100 metres. Stay low until you're ready to shoot.")
    a("magic_launchers", L, "Your pod has the three launchers. Pop up, fire a Maverick, then get low again.")
    a("magic_sam_done", L, "SAM site destroyed! The sky is ours again over there. Head home, Warthog.")
    a("magic_convoy_road", L, "You should see the convoy on the road now. Weapons free.")
    a("magic_convoy_done", L, "That convoy isn't going anywhere. Good work, return to base.")
    a("magic_spot_armour", L, "Magic: the armour is somewhere past the SPOT marker. Our troops are at the green smoke.")
    a("magic_hawg_done", L, "Warthog, Magic. Hawg flight has finished the convoy area. Nothing more to do there. Return to base.")

    # ---- Hammer (JTAC) and the rest: the second male voice
    a("jtac_standing", H, "Hammer standing by. Check in with me when you're close.")
    a("jtac_contact", H, "Warthog, Hammer. Troops in contact, we need you overhead now.")
    a("jtac_green", H, "Friendly armour is marked with green smoke. Orange panels on the roofs.")
    a("jtac_marking", H, "Marking the target with red smoke. From the red smoke, enemy armour. Cleared hot!")
    a("jtac_missile", H, "Missile launch! Break hard and get low, flares are going!")
    a("jtac_cease", H, "Cease fire! Cease fire! You hit friendlies!")
    a("jtac_done", H, "All targets destroyed. Thanks Warthog, you saved us. Cleared to return to base.")
    a("shell_precontact", H, "Warthog 1, Shell 1, cleared to pre-contact. Boom is ready.")
    a("shell_stabilized", H, "Stabilized. Hold there.")
    a("shell_contact", H, "Contact. Fuel flowing.")
    a("shell_contact2", H, "Contact.")
    a("shell_full", H, "Warthog 1, you're full. Disconnect. Cleared off, good hunting.")
    a("shell_outside", H, "Disconnect. You went outside the limits.")
    a("shell_movement", H, "Disconnect. Too much movement there.")
    a("wing_rejoin", D, "Copy, rejoining on your right wing.")
    a("wing_winch_stay", D, "I'm Winchester, no rounds left. Staying with you.")
    a("wing_no_targets", D, "No targets in sight from here. Staying on your wing.")
    a("wing_eject", D, "I'm hit bad, I can't hold it! Warthog 2 ejecting!")
    a("wing_home", D, "Warthog 2 is hit, too much damage. Heading home.")
    a("wing_landing", D, "Warthog 2, landing after you. Nice flying.")
    a("wing_clear", D, "Target area looks clear. Rejoining.")
    a("wing_winch", D, "Winchester, out of rounds. Rejoining.")
    a("lift_ready", H, "Warthog, Lift flight. Two helicopters loaded with troops. We go when you're with us.")
    a("flares", H, "Missile! Missile! Flares, flares!")
    a("lift_hit_bad", H, "We're hit bad! Get those guns off us!")
    a("lift_taking_fire", H, "Taking fire! Taking fire!")
    a("lift_lifting", H, "Lift flight lifting now. Stay ahead of us and clear the way, Warthog.")
    a("lift_lz_hot", H, "The LZ is hot! AA gun and missile teams. We'll hold short until you clear it.")
    a("lift_going", H, "LZ looks clear. Lift flight going in.")
    a("lift_touchdown", H, "Touchdown. Troops are out, go, go, go!")
    a("lift_clear", H, "Lift flight is clear and heading home. Thanks for the cover, Warthog!")
    a("pilot_found", H, "They've found me! They've...")
    a("jolly_onway", H, "Jolly 1 on the way. We'll hold short until you clear the area.")
    a("jolly_going", H, "Area looks clear. Jolly going in for the pickup.")
    a("pilot_thanks", H, "We're clear. Thanks, Warthog, I owe you one!")
    a("hawg_ready", H, "Warthog, Hawg flight. Three jets with laser bombs, waiting on your marks.")
    a("hawg_eyes", H, "You have eyes on them? Put a rocket right on them and we'll bomb your smoke.")
    a("hawg_near_troops", H, "Negative! That smoke is right next to our troops. Mark again, further from them.")
    a("hawg_nothing", H, "Nothing near your smoke, Warthog. Put the rocket closer to the vehicles.")
    a("anvil_welcome", H, "Warthog 1, Anvil. Welcome to the strip. Fuel and bombs are on the pad, help yourself.")
    a("anvil_goodluck", H, "Warthog 1, Anvil. Good luck out there.")
    a("lion_fox", N, "Lion 11, Fox two!")
    a("lion_splash", N, "Lion 11, splash one MiG! We've got you covered, Warthog.")
    a("lion_splash2", N, "Lion 11, splash another one. Still with you, Warthog.")
    a("lion_overhead", N, "Lion 11 is overhead, Warthog. We have the high cover.")
    a("lion_bingo", N, "Lion 11, bingo fuel. Heading back to our patrol. Good luck, Warthog.")
    a("lion_unable", N, "Warthog 1, Lion 11, unable right now.")
    a("nail_nothing", H, "Warthog 1, Nail 21, nothing moving within 12 km of you. Keep looking.")
    # the enemy calls about the MiGs (migs.c), said by Magic
    a("mig_practice", L, "Two MiGs, dead ahead, 14 km and coming at you! Triangle to the AIM-9s.", "Two MiGs, dead ahead, 14 km and coming at you! Triangle to the A I M nines.")
    a("mig_practice_helo", L, "Two MiGs, dead ahead, 14 km and hunting you! Get low, behind a hill. Your gunner can hit one that comes round low.")
    a("mig_carrier", L, "Rhino, Magic. Kessar Pact MiGs are about. Past 12 km from the ship, expect company. Close in, it's quiet.")
    a("mig_trailing", L, "That MiG is trailing smoke and running for home.")
    a("mig_helo_trailing", L, "That helicopter is smoking and turning back.")
    a("mig_spotted", L, "The MiGs have spotted you! Get lower and put a hill between you and them.")
    a("mig_bingo", L, "The MiGs are low on fuel and heading home.")
    a("mig_helos_back", L, "The enemy helicopters are turning back.")
    # the tower: the exact lines first
    for n, p in (("tw_cancel", "Warthog 1, roger, guided approach cancelled. Report final."),
                 ("tw_four_nogear", "Warthog 1, four miles. Check your gear is down."),
                 ("tw_four_busy", "Warthog 1, four miles, continue. Traffic on the runway."),
                 ("tw_decision", "Warthog 1, at decision height, runway dead ahead. Continue visual, cleared to land."),
                 ("tw_no_clearance", "Warthog 1, you're on the runway without clearance. Call ready for take-off."),
                 ("tw_welcome", "Warthog 1, welcome home. Turn off at the next taxiway and taxi to parking."),
                 ("tw_airborne", "Warthog 1, airborne. Contact Magic. Good hunting."),
                 ("tw_climbing", "Warthog 1, climbing out. Ask for another guided approach when you're ready."),
                 ("tw_check_gear", "Warthog 1, check your gear is down.")):
        a(n, H, p)

    # Magic answers "what's next" with the prompt on screen (said as "Warthog 1, <the prompt>")
    # Magic answers "what's next" with the prompt (short sentences that come after "Warthog 1, ")
    for n, p, s in (
            ("next_refuel", "Refuel and load weapons from the pause menu, then take off and finish the job", None),
            ("next_finish", "Fly back to the {0} marker and finish the job", None),
            ("next_rearm", "Out of weapons: land at {0} ({1}) to rearm", "Out of weapons: land at {0} to rearm."),
            ("next_fuel", "Low on fuel: land at {0} ({1}) or join the tanker", "Low on fuel: land at {0}, or join the tanker."),
            ("next_lift", "Take off and fly to the LIFT marker to meet the helicopters", None),
            ("next_hud", "Take off and fly to the {0} marker on the HUD", None),
            ("next_green", "Look for the green smoke near the CAS marker", None),
            ("next_red", "Attack the vehicles at the red smoke, not the green", None),
            ("next_ahead", "Fly ahead of the helicopters and clear the way to the LZ", None),
            ("next_lz", "Destroy the enemy at the LZ so the helicopters can land", None),
            ("next_cover", "Cover the helicopters while they land", None),
            ("next_pilot", "Protect the pilot at the orange smoke: stop the trucks coming that way", None),
            ("next_jolly", "Cover Jolly 1 while it picks up the pilot", None),
            ("next_search", "Search past the SPOT marker for Pact vehicles (fly within 2.5 km)", None),
            ("next_mark", "Mark the vehicles: fire a rocket so it lands within 300 m of them", None),
            ("next_bombs", "Bombs on the way. Mark the next group ({0} bomb run{1} left)", "Bombs on the way. Mark the next group."),
            ("next_last", "That was Hawg flight's last bomb run: finish the rest with your gun and rockets", None),
            ("next_aim", "Check your aim: green smoke and orange panels are friendly", None),
            ("next_bunkers", "Destroy the three bunkers (bombs work best)", None),
            ("next_low", "Fly low (under 100 m) toward the SAM marker", "Fly low, under 100 meters, toward the Sam marker."),
            ("next_sam", "Destroy the three SAM launchers (lock with Square, fire with Circle)", "Destroy the three Sam launchers."),
            ("next_convoy", "Destroy at least six vehicles in the convoy", None),
            ("next_done", "Mission done. Fly back to {0} and land", None),
            ("next_lost", "Mission lost. Fly back to {0} and land", None)):
        pat = p.replace("{0}", "{0:any}").replace("{1}", "{1:any}").replace("{2}", "{2:any}")
        sp = (s or pat).replace("{0:any}", "{0}").replace("{1:any}", "{1}").replace("{2:any}", "{2}")
        # the prompt on screen has no full stop, so the line ends with the full stop the voice says
        a(n, L, "Warthog 1, " + pat, "Warthog 1, " + sp + ".")


    # ============================================================ lines with changeable parts

    # you: "Fort Talon Tower, Warthog 1, ..." is shown; said "Tower, Warthog 1, ...". Your own calls alternate voices.
    for n, v, p, s in (
            ("you_start_tw", N, "request start-up.", "request start up."),
            ("you_taxi_tw", H, "ready to taxi.", None),
            ("you_takeoff_tw", N, "ready for take-off.", "ready for takeoff."),
            ("you_inbound_tw", H, "inbound for landing.", None),
            ("you_guided_tw", N, "request a guided approach.", None),
            ("you_guided_cancel_tw", H, "cancel the guided approach, I'll land visually.", None),
            ("you_again_tw", N, "say again your last.", None),
            ("you_next_tw", H, "what's next?", None)):
        a(n, v, "{0:name}, Warthog 1, " + p, "Tower, Warthog 1, " + (s or p))

    # Magic
    a("magic_bandit1", L, "Warthog 1, Magic, one bandit, bearing {0:digit}, {1:any}, angels {2:digit}, {3:any}.",
      "Warthog 1, Magic, one bandit, bearing {0}, {1}, angels {2}, {3}.")
    a("magic_bandits", L, "Warthog 1, Magic, {0:digit} bandits, nearest bearing {1:digit}, {2:any}, angels {3:digit}, {4:any}.",
      "Warthog 1, Magic, {0} bandits, nearest bearing {1}, {2}, angels {3}, {4}.")
    a("magic_strip_dir", L, "Warthog 1, Magic, {0:any} is bearing {1:digit} for {2:any}. Dirt runway {3:any}.",
      "Warthog 1, Magic, {0} is bearing {1} for {2}. Dirt runway {3}.")
    a("magic_tanker", L, "Warthog 1, Magic, {0:any} is bearing {1:digit} for {2:any}, angels {3:digit}. Join on the boom.",
      "Warthog 1, Magic, {0} is bearing {1} for {2}, angels {3}. Join on the boom.")
    a("magic_home", L, "Warthog 1, Magic, {0:any} is bearing {1:digit} for {2:any}.", "Warthog 1, Magic, {0} is bearing {1} for {2}.")
    a("magic_grid", L, "Warthog 1, Magic, target area grid {0:any}, bearing {1:digit} for {2:any}.",
      "Warthog 1, Magic, target area grid {0}, bearing {1} for {2}.")
    a("magic_closed", L, "Warthog 1, Magic, negative, {0:any} is closed.", "Warthog 1, Magic, negative, {0} is closed.")
    a("magic_winchester", L, "Warthog 1, Magic, copy Winchester. {0:any} is open, {1:any}. Land there to rearm.",
      "Warthog 1, Magic, copy Winchester. {0} is open, {1}. Land there to rearm.")
    a("magic_bingo", L, "Warthog 1, Magic, copy bingo fuel. {0:any} is {1:any}, or call for the tanker.",
      "Warthog 1, Magic, copy bingo fuel. {0} is {1}, or call for the tanker.")
    a("magic_lion", L, "Lion 11, two Hornets, {0:any}, bearing {1:digit} for {2:any}, angels {3:digit}.",
      "Lion 11, two Hornets, {0}, bearing {1} for {2}, angels {3}.")
    a("magic_nail", L, "Nail 21, a Bronco spotter over the front, bearing {0:digit} for {1:any}.",
      "Nail 21, a Bronco spotter over the front, bearing {0} for {1}.")
    a("magic_dustoff", L, "Dustoff 1, {0:any}, bearing {1:digit} for {2:any}. Herky 61 and Magic are behind the base.",
      "Dustoff 1, {0}, bearing {1} for {2}. Herky 61 and Magic are behind the base.")
    a("magic_hq", L, "Warthog, Magic. Bunkers at grid {0:any}. Expect AA guns. Good hunting.",
      "Warthog, Magic. Bunkers at grid {0}. Expect A A guns. Good hunting.")
    a("magic_sam", L, "Warthog, Magic. SAM site active near grid {0:any}. Come in low, under its radar.",
      "Warthog, Magic. SAM site active near grid {0}. Come in low, under its radar.")
    a("magic_csar", L, "Warthog, Magic. {0:any} is down near grid {1:any}. Jolly 1 is ready to go in.",
      "Warthog, Magic. {0} is down near grid {1}. Jolly 1 is ready to go in.")
    a("magic_convoy", L, "Warthog, Magic. Convoy on the move near grid {0:any}, eight vehicles.",
      "Warthog, Magic. Convoy on the move near grid {0}, eight vehicles.")
    # the two sizes of the MiG calls: "Two ..." before "An ...", "A ..." before "an ..." (the longer fixed text is more specific)
    a("magic_mig_helo2", L, "{0:name}, Magic. Two bandits, MiGs, {1:any} of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.",
      "{0}, Magic. Two bandits, MiGs, {1} of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.")
    a("magic_mig_helo1", L, "{0:name}, Magic. A bandit, a MiG, {1:any} of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.",
      "{0}, Magic. A bandit, a MiG, {1} of you, 22 km, hunting helicopters! Get low and keep a hill between you; down there they can't see you from far.")
    a("magic_mig_fast2", L, "{0:name}, Magic. Two bandits, MiGs, {1:any} of you, 22 km and closing fast! Choose your AIM-9s.",
      "{0}, Magic. Two bandits, MiGs, {1} of you, 22 km and closing fast! Choose your A I M nines.")
    a("magic_mig_fast1", L, "{0:name}, Magic. A bandit, a MiG, {1:any} of you, 22 km and closing fast! Choose your AIM-9s.",
      "{0}, Magic. A bandit, a MiG, {1} of you, 22 km and closing fast! Choose your A I M nines.")
    a("magic_helos_you2", L, "{0:name}, Magic. Two enemy attack helicopters, low, coming in from the {1:any} toward {2:any}. Weapons free your gunner; his 30 mm will take them.",
      "{0}, Magic. Two enemy attack helicopters, low, coming in from the {1} toward {2}. Weapons free your gunner; his 30 millimeter will take them.")
    a("magic_helos_you1", L, "{0:name}, Magic. An enemy attack helicopter, low, coming in from the {1:any} toward {2:any}. Weapons free your gunner; his 30 mm will take it.",
      "{0}, Magic. An enemy attack helicopter, low, coming in from the {1} toward {2}. Weapons free your gunner; his 30 millimeter will take it.")
    a("magic_helos2", L, "Warthog, Magic. Two enemy attack helicopters, low, coming in from the {0:any} toward {1:any}. Your gun or AIM-9s will take them.",
      "Warthog, Magic. Two enemy attack helicopters, low, coming in from the {0} toward {1}. Your gun or A I M nines will take them.")
    a("magic_helos1", L, "Warthog, Magic. An enemy attack helicopter, low, coming in from the {0:any} toward {1:any}. Your gun or AIM-9s will take it.",
      "Warthog, Magic. An enemy attack helicopter, low, coming in from the {0} toward {1}. Your gun or A I M nines will take it.")
    a("magic_fob_trucks", L, "Magic: Pact trucks are closing on {0:any}. Hurry, Warthog.", "Magic: Pact trucks are closing on {0}. Hurry, Warthog.")
    # the reason the mission ended is spoken by the game from the crash list (see radio_crash in campaign.c)
    a("magic_lost", L, "Magic: {0:any}. Nothing more to do there, Warthog. Return to base.", "Magic: {0}.")
    # Hammer
    a("jtac_tanks", H, "Enemy tanks are about 600 metres {0:any} of the green smoke.", "Enemy tanks are about 600 metres {0} of the green smoke.")
    a("jtac_still", H, "Hammer: targets are still {0:any} of the green smoke, 600 metres. Cleared hot.",
      "Hammer: targets are still {0} of the green smoke, 600 metres. Cleared hot.")
    for i, good in enumerate(("Good hits!", "Shack! Target destroyed.", "Good effects. Keep it coming.", "That one's burning. Nice work.")):
        a("jtac_good%d" % i, H, good + " {0:digit} left.", good + " {0} left.")

    # your wingman
    a("wing_up", DC, "Warthog 2, {0:any}, is up, joining on your right wing. Tap WING to send me after targets.",
      "Warthog 2, {0}, is up, joining on your right wing. Tap wing to send me after targets.")
    a("wing_winchester", D, "Winchester, no rounds left, {0:any}. {1:digit} kill{2:any} so far.",
      "Winchester, no rounds left, {0}. {1} kill{2} so far.")
    a("wing_rounds", D, "{0:digit} rounds left, {1:any}. {2:digit} kill{3:any} so far.",
      "{0} rounds left, {1}. {2} kill{3} so far.")
    a("wing_going", D, "Copy, going after the {0:any}. Covering you.", "Copy, going after the {0}. Covering you.")
    a("wing_hit", D, "Warthog 2, I'm hit by {0:any}, still flying.", "Warthog 2, I'm hit by {0}, still flying.")
    a("wing_next", DC, "Next, the {0:any}.", "Next, the {0}.")

    # the helicopters, Jolly, Hawg flight, Lion, Nail
    a("lift_down", H, "{0:any} is down! {0:any} is down!", "{0} is down! {0} is down!")
    a("lift_holding", H, "Lift is holding short. The LZ is still hot, {0:digit} left down there.",
      "Lift is holding short. The LZ is still hot, {0} left down there.")
    a("pilot_smoke", H, "Warthog, {0:any}! Orange smoke is me. Trucks coming from the {1:any}!",
      "Warthog, {0}! Orange smoke is me. Trucks coming from the {1}!")
    a("jolly_holding", H, "Jolly holding short. Too hot to go in, {0:digit} enemy near the pilot.",
      "Jolly holding short. Too hot to go in, {0} enemy near the pilot.")
    a("jolly_onboard", H, "{0:any} is on board! Jolly heading home.", "{0} is on board! Jolly heading home.")
    a("hawg_hot", H, "{0:any} has your smoke. Target is right on it. In hot!", "{0} has your smoke. Target is right on it. In hot!")
    a("hawg_hot_away", H, "{0:any} has your smoke. Target {1:any} of it. In hot!", "{0} has your smoke. Target {1} of it. In hot!")
    a("lion_cover", N, "Warthog 1, Lion 11, two Hornets on the way, {0:any} out. We'll keep the MiGs off you for a few minutes.",
      "Warthog 1, Lion 11, two Hornets on the way, {0} out. We'll keep the MiGs off you for a few minutes.")
    a("nail_smoke", H, "Warthog 1, Nail 21, smoke is down! {0:any} at the white smoke, bearing {1:digit} for {2:any} from you. It's marked.",
      "Warthog 1, Nail 21, smoke is down! {0} at the white smoke, bearing {1} for {2} from you. It's marked.")
    # the MiG calls
    a("mig_raid", L, "{0:name}, Magic. {1:any}, {2:any} of you, 24 km, hot! Select AIM-9.",
      "{0}, Magic. {1}, {2} of you, 24 km, hot! Select A I M nine.")
    a("mig_helo_down", L, "Enemy helicopter down! Good kill, {0:name}.", "Enemy helicopter down! Good kill, {0}.")
    a("mig_splash", L, "Splash one MiG! Good kill, {0:name}.", "Splash one MiG! Good kill, {0}.")
    a("mig_splash2", L, "Splash another MiG! Good shooting, {0:name}.", "Splash another MiG! Good shooting, {0}.")

    # the tower: the controlled approach, the shows, the traffic and the tower's own answers to the calls above
    a("tw_start", H, "Warthog 1, {0:any}, start-up approved, {1:any}.", "Warthog 1, {0}, start-up approved, {1}.")
    a("tw_taxi", H, "Warthog 1, taxi to runway {0:any} and hold short. {1:any} is {2:any}.", "Warthog 1, taxi to runway {0} and hold short. {1} is {2}.")
    a("tw_taxi_ready", H, "Warthog 1, taxi to runway {0:any} and hold short. Call when ready.", "Warthog 1, taxi to runway {0} and hold short. Call when ready.")
    a("tw_takeoff", H, "Warthog 1, {0:any}, runway {1:any}, cleared for take-off. Good hunting.", "Warthog 1, {0}, runway {1}, cleared for takeoff. Good hunting.")
    a("tw_hold", H, "Warthog 1, hold short runway {0:any}, {1:any} is {2:any}. I'll call you.", "Warthog 1, hold short runway {0}, {1} is {2}. I'll call you.")
    a("tw_lineup", H, "Warthog 1, line up on runway {0:any} and wait. {1:any}.", "Warthog 1, line up on runway {0} and wait. {1}.")
    a("tw_inbound", H, "Warthog 1, you're {0:any} {1:any} of the field. Runway {2:any}, {3:any}. Gear down and report final.",
      "Warthog 1, you're {0} {1} of the field. Runway {2}, {3}. Gear down and report final.")
    a("tw_weather", H, "Warthog 1, {0:any}. Ask for a guided approach and I'll talk you down.", "Warthog 1, {0}. Ask for a guided approach and I'll talk you down.")
    a("tw_radar", H, "Warthog 1, radar contact. Guided approach to runway {0:any}, I'll talk you down.", "Warthog 1, radar contact. Guided approach to runway {0}, I'll talk you down.")
    a("tw_mayday", H, "Warthog 1, roger your mayday. Runway {0:any} is yours, {1:any}. Fire crews are standing by.", "Warthog 1, roger your mayday. Runway {0} is yours, {1}. Fire crews are standing by.")
    a("tw_four_cleared", H, "Warthog 1, four miles, gear down. Runway {0:any}, {1:any}, cleared to land.", "Warthog 1, four miles, gear down. Runway {0}, {1}, cleared to land.")
    a("tw_land", H, "Warthog 1, runway {0:any}, {1:any}, cleared to land.", "Warthog 1, runway {0}, {1}, cleared to land.")
    a("tw_lineup_go", H, "Warthog 1, runway {0:any}, {1:any}, line up, cleared for take-off.", "Warthog 1, runway {0}, {1}, line up, cleared for takeoff.")
    a("tw_takeoff_clear", H, "Warthog 1, runway {0:any}, cleared for take-off.", "Warthog 1, runway {0}, cleared for takeoff.")
    a("tw_continue", H, "Warthog 1, continue. {0:any} is on the runway.", "Warthog 1, continue. {0} is on the runway.")
    a("tw_traffic_push", H, "{0:name}, push-back approved.", "{0}, push back approved.")
    a("tw_traffic_takeoff", H, "{0:name}, runway {1:any}, cleared for take-off.", "{0}, runway {1}, cleared for takeoff.")
    a("tw_traffic_land", H, "{0:name}, runway {1:any}, cleared to land.", "{0}, runway {1}, cleared to land.")
    a("tw_traffic_go", H, "{0:name}, go around, the runway is occupied.", "{0}, go around, the runway is occupied.")
    # the talk-down: a fixed first part (heading) and a fixed last part (height), the distance between
    a("tw_go_busy", H, "Warthog 1, go around! The runway is busy. Climb runway heading to {0:any}.",
      "Warthog 1, go around! The runway is busy. Climb runway heading to {0}.")
    a("tw_go_gear", H, "Warthog 1, go around! Your gear is up! Climb runway heading to {0:any}.",
      "Warthog 1, go around! Your gear is up! Climb runway heading to {0}.")
    a("tw_talk", H, "Warthog 1, {0:any}. {1:any}. {2:any}.", "Warthog 1, {0}. {1}. {2}.")



def _parts(s):
    """yields ("lit", text) and ("part", id, kind) for a pattern or spoken text"""
    i, lit = 0, ""
    while i < len(s):
        if s[i] == "{":
            j = s.index("}", i)
            pid, _, kind = s[i + 1:j].partition(":")
            if lit:
                yield ("lit", lit)
                lit = ""
            yield ("part", int(pid), kind or "plain")
            i = j + 1
        else:
            lit += s[i]
            i += 1
    if lit:
        yield ("lit", lit)


def _esc(t, extra=""):
    """a C string literal body: quotes, backslashes and the markers \\x80..\\x9f escaped"""
    out = ""
    for c in t:
        if c == "\\":
            out += "\\\\"
        elif c == '"':
            out += '\\"'
        elif 0x80 <= ord(c) <= 0x9f:
            out += "\\x%02x" % ord(c) + extra
        else:
            out += c
    return out


def marked(s):
    """the pattern with each part as the two marker characters (0x80+id, 0x90+kind)"""
    out = ""
    for p in _parts(s):
        if p[0] == "lit":
            out += p[1]
        else:
            out += chr(0x80 + p[1]) + chr(KIND[p[2]])
    return out


def pattern_c(s):
    """the pattern as the C source of a string literal: the markers are \\x80..\\x9f, each followed by ""
    so the hex escape ends there and the next character is read on its own"""
    return '"%s"' % _esc(marked(s), '""')


def spoken_c(s):
    """the words said, as the C source of a string literal (<0> where the pattern's words go)"""
    out = ""
    for p in _parts(s):
        if p[0] == "lit":
            out += p[1]
        else:
            out += "<%d>" % p[1]
    return '"%s"' % _esc(out)


def write_header(path):
    rows = []
    for name, voice, pattern, spoken in LINES:
        rows.append('    X("%s", V_%s, %s, %s) \\' % (name, voice.upper(), '"%s"' % _esc(marked(pattern), '""'), spoken_c(spoken)))
    text = """/* radio_voices_gen.h - written by tools/radio_lines.py from its list of spoken radio lines. Do not edit by hand.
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

#define RV_LINES(X) \\
%s

#define RV_COUNT %d

#endif
""" % ("\n".join(rows), len(LINES))
    with open(path, "w") as f:
        f.write(text)
    return len(LINES)


if __name__ == "__main__":
    build()
    if "--say" in sys.argv:
        for name, voice, pattern, spoken in LINES:
            print("%s|%s|%s" % (name, voice, spoken))
    elif "--names" in sys.argv:
        for name, voice, pattern, spoken in LINES:
            print("%s %s" % (name, voice))
    elif "--index" in sys.argv:
        for name, voice, pattern, spoken in LINES:
            print("%s" % name)
    else:
        n = write_header(os.path.join(ROOT, "src", "radio_voices_gen.h"))
        print("wrote src/radio_voices_gen.h: %d lines" % n)
