# Warthog

A low-poly A-10 Warthog flight sim for the PS Vita, written in C with VitaSDK.

Work in progress. The first flyable version is being built on a branch.

## Training lessons

Pause and pick **Training lessons**. Nine short lessons put the jet where it needs to be, show one
step at a time at the top of the screen and move on by themselves when you have done it:

1. Starting the jet  2. Take-off  3. Landing  4. Gun and rockets  5. Mavericks and the pod
6. GBU-12 laser bombs  7. MiGs and AIM-9s  8. Air refueling  9. Emergencies

Passed lessons get a tick. "Stop this lesson" in the pause menu leaves one early.

## Radio

Tap **RADIO** while flying (just under CAM) to open the radio menu. Pick who to call, then what to say.
Your call goes out on the radio box and the answer comes a moment later.

- **Tower** (the nearest airfield, up to about 80 km away): request start-up, request taxi, ready for take-off,
  inbound for landing, and declare an emergency when you are hit or lose an engine. The tower gives you the
  runway into the wind, the wind itself, and where you are from the field.
- **Warthog 2** (your wingman, on campaign sorties): attack my locked target, rejoin on my wing, say your status
  (rounds left, damage, kills).
- **Magic** (the AWACS): request picture (where the MiGs are, how high, and whether they are coming at you),
  vector to home base, vector to the target area on a mission, request tanker (see Air refueling), and vector
  to the forward strip (see Forward airstrip).
- **Mission** (the JTAC, the helicopters or the downed pilot): say again their last call, or ask what's next.

Calls that make no sense right now are greyed out with the reason underneath. Tap outside the menu to close it.

## Weather and time of day

Campaign missions now come at dawn, in the day, at dusk or at night, in clear skies, cloud, rain or fog.
The briefing shows each mission's conditions beside it and adds a tip. When you take the mission the clock
moves on to that time (a dawn mission waits for the next morning) and the sky turns to that weather until
you land. The first mission of a new war is always in daylight with clear skies.

- **Night:** tap NVG to see the ground.
- **Rain:** low cloud, and the runway is wet, so the brakes grip less. In the cockpit, drops land on the
  canopy glass, sit still while you are parked and get pushed back across the glass by the air once you
  roll. Outside views show the rain falling in the world. Settings > Rain turns it Off, Light or Heavy.
- **Fog:** the ground fades out past a couple of kilometres. Enemy gunners and missile teams see you later
  too (the SAM radar doesn't care), so the targeting pod is your friend.

Settings > Weather also has "Always fog" for free flight.

## Ground crew

Parked at a base, the ground crew do the work in front of you instead of it happening at once:

- **Fuel truck:** Refuel in the pause menu sends the truck. It drives up beside the right wing, the fuel man runs the hose to the jet and you watch the gauge climb.
- **Weapons loaders:** close the loadout screen and two loaders bring a lift cart. They take down what has to come off and raise each new store to its pylon, one at a time, then fill the gun. A new drop tank comes full.
- **Crew chief:** after a sortie, or with Fix the jet in the pause menu, the crew chief walks to the engines and fixes the damage.

A panel at the bottom right shows each job. Tap **SKIP** to have the rest done at once. If you taxi away, the crew hurry and finish too. Settings > Gameplay > Ground crew turns them off.

## The war map

The front is split into nine sectors, A to I, from west to east. The little map in the briefing shows each sector's letter under the front line.

- **Pick a sector:** press L or R in the briefing (or tap the map) to ask for missions in one sector. The map shades that column, and missions 2 and 3 move there. Press again past I, or tap the same sector twice, for all sectors.
- **Pact attacks:** the Pact plans an attack where your line is weakest, or where you have not flown for a while. A red arrow on the map shows the sector and the day. A day ahead, the briefing warns you in yellow. On the day, the warning turns red and mission 1 (close air support) is in that sector.
- **Stop it:** finish a front-line mission in that sector on the day (close air support, helicopter escort, airborne spotter or convoy hunt) and the attack is stopped, for 300 extra points. A failed mission there only slows it. Fly somewhere else, or take the day off, and the Pact breaks through and pushes your line back. A day off never loses the base by itself.

The debrief says what came of the attack, and the next one is planned straight away.

## Your pilot career

Your rank now goes on from war to war. When a war ends (won, lost or given up), its score goes into your career, and the next war starts you at the rank you reached. There are two new ranks above Colonel: Brigadier General and Major General. Each rank has its insignia, from the gold bar of a Second Lieutenant to the two stars of a Major General.

There are four new medals: MiG Killer (shoot down a MiG), Night Hawk (finish a mission at night), All Weather (finish a mission in rain or fog) and the Victory Medal (fly the sortie that wins the war). A medal can be won once in each war, and your career counts how many times you have won it.

In the briefing, press triangle (or tap your rank) for the pilot record. It has three pages; switch with L and R:

- **This war:** the record of the war you are fighting.
- **Career:** every war added up, the ladder of ranks, and every medal with when you first won it.
- **Logbook:** a line for each sortie you fly: the war and day, the mission, the time and weather, how it went, your kills, the score and your wingman. Up and down scroll it. It keeps your last 150 sorties.

The career is kept in its own file (career.bin), so starting a new war never clears it.

## Your squadron

Your wingman, Warthog 2, is now one of six named pilots in your squadron. Each has a callsign and a level:
Rookie, Wingman, Veteran or Ace. Pilots gain experience for every sortie they bring home, every enemy they
destroy and every mission done. A better pilot shoots straighter, fires from further out and gets hit less.

- **Pick your wingman** in the briefing: Square goes to the next pilot ready to fly (then nobody, to fly alone).
  Select, or a tap on the wingman row, opens the **Squadron** page with everyone's level, sorties, kills and status.
- **Shot down:** your wingman ejects and goes missing. For the next two days a **Rescue** mission for that pilot
  is on the missions board, where they came down. Bring them home and they rest two days, then fly again.
  Leave it too long, or let the Pact reach them, and they are captured until the war ends.
- A wingman who comes home badly hurt takes a day or two off. When the squadron runs short, a rookie joins.
- When a war ends, the next one starts with the same squadron, and the captured pilots come home.

## The tower talks to you

The tower now runs the field like a real one.

- **Taxi and take-off:** ask for taxi, then call ready. If another jet is landing, the tower holds you short and
  clears you onto the runway once it is clear. Roll onto the runway without a clearance and the tower warns you.
- **Landing:** call inbound. Line up with the runway in use and the tower clears you to land, tells you to check
  your gear, or sends you around if the runway is busy. After you stop it says welcome home.
- **Guided approach in bad weather:** in fog, heavy rain, low cloud or at night the tower offers to talk you down.
  Pick **RADIO > Tower > Request guided approach**. The tower gives you headings to turn to, tells you when to
  start down and whether you are high or low, and counts the miles to touchdown. A small **GUIDED APPROACH** box
  shows the same: a course needle, a glide needle, the heading to fly and the distance. At decision height the
  tower clears you to land if you are lined up, or sends you around if you are too high, too low, off to one side
  or the gear is up. After a go-around, ask for another approach.
- Near the main base you also hear the tower talking to the other jets.

## A busy main base

The main base is alive. Five other A-10s (Hawg 31, Hawg 32, Tusk 41, Tusk 42, Boar 51) park in a row on the apron. A yellow tug pushes one back, it taxis along the new taxiway beside the runway, waits at the hold line, takes off into the wind and flies away. Later it comes back on a long final, lands, turns off and taxis back to its spot, where its crew chief waits. Only one jet uses the runway at a time.

Trucks drive round the base (a pickup to the base square, the fuel bowser, a cargo truck to the hangar and a patrol jeep on the far side of the runway), and people walk between the buildings. Everyone stops for you: a jet waits at the hold line while you are on the runway or landing, and one on final goes around. Settings > Gameplay > Base traffic turns it all off.

## Other aircraft in the sky

You are not alone up there. Seven friendly aircraft fly their own sorties while you play:

- **Magic:** an E-3 AWACS with its turning radar dish, flying a long loop high up behind the base.
- **Lion 11 and Lion 12:** two F/A-18 Hornets on fighter patrol between the base and the front.
- **Nail 21:** an OV-10 Bronco spotter circling just behind the front.
- **Dustoff 1 and Dustoff 2:** two UH-60 Black Hawks. They sit on the new helipads on the main base's apron, lift off, fly low to a landing zone behind the front, land, wait and fly home again.
- **Herky 61:** a C-130 on a slow loop behind the base.

At night they show their wingtip lights and strobes. You can talk to them: RADIO > Other flights. Magic tells you who is up and where, Nail 21 finds the nearest enemy within 12 km and marks it with white smoke, and Lion flight flies over to keep the MiGs off you for a few minutes. Settings > Gameplay > Other aircraft turns them all off.

## Walk into the buildings

The ops building, the mess hall at the main base and the hangar at the airfield have insides now. Walk up to the door and in:

- **Briefing room (ops building):** benches facing the screen with the map of the front. Stand at the front for the missions, use the map table for the world map, and ask the duty officer for your record.
- **Mess hall:** tables, the line at the counter and the cook, who tells you what's on today. The news board by the door says how the war is going.
- **Hangar:** a spare A-10 in for work, mechanics, bombs on a cart and the crew chief, who tells you how your jet is. The door is big enough to drive the car in.
- **Base Exchange (main base):** the shop. Your campaign sorties earn mission points, and the clerk sells helmet colours and nose art for your jet with them (a shark mouth, flames, a lightning bolt and more). It is all for fun: points are earned in the game, never bought. You wear the helmet in the seat, seen through the canopy from the outside views.

The lamps stay on at night. Only the rooms near you are drawn with their insides.

## Air refueling

Running low far from home? Open the radio and pick **Magic > Request tanker**. Shell 1, a KC-135 tanker,
turns up about 5 km in front of you at your height, flying your way at about 235 knots.

- **Join:** close in from behind and below, and ease the throttle back as you get near. The HUD shows how
  much faster than Shell 1 you are, then which way to the box under the boom: UP or DOWN, FWD or BACK,
  LEFT or RIGHT, in metres (green when you are close enough).
- **Contact:** hold still in the box for a moment and the boom operator puts the boom into the receptacle on
  your nose. Two rows of lights under the tanker show the way too: amber says which way to move, green says hold.
- **Fuel:** about 30 kg a second, into the jet's own tanks first, then the drop tanks. Shell 1 tells you when
  you are full and the boom comes out.
- **Disconnect:** move too far or too fast and the boom comes out by itself. Wait a few seconds and go back in.

Training lesson 8 walks you through it.

## Forward airstrip

Anvil Strip (ANVL) is a rough dirt runway about 11 km behind the front line, much closer to the fighting than
Fort Talon. It has a small field camp: tents behind sandbags, a radio mast, a fuel bladder, an ammo dump under a
camouflage net, and orange panels along the runway edges (dim amber lights at night).

- **Rearm in the middle of a sortie:** land at the strip, stop, then pause and pick **Refuel** and
  **Load weapons**, the same as at the base. Take off again and finish the job. What you load there doesn't
  count as used in the debrief.
- **Magic helps:** when you're out of weapons (Winchester) or low on fuel (bingo), Magic gives you the way to
  the strip and a blue ANVL marker shows on the HUD. You can also ask any time: **Magic > Vector to forward strip**.
- **Not home:** the debrief and new missions are still at Fort Talon.
- **It follows the war:** after each debrief the strip moves up if the front has pushed far ahead, and it closes
  if the front comes too close to the base. It shows on the map and the war map as a blue triangle.

The runway is dirt, so expect a bumpier roll and less grip when braking.

## The land: hills, mountains, roads and towns

Both maps go on forever, and the land is the same every time you fly over it.

- **Talon Plains:** farmland with rolling hills. Further from Fort Talon there are groups of steeper hills,
  and about 45 km east a long mountain range runs north to south, with snow on the high peaks (over 3,000 m)
  and a few low passes. Far out (60 km and more) other ranges wind across the plains. The base and the
  approaches to its runway stay low and clear.
- **Gull Coast:** the sea and beaches in the west, a green coastal plain with hills further inland, and the
  high snowy mountains in the east.
- **Towns:** villages of 5 to 20 houses along their road, towns of 30 to 80 buildings with a main street, a
  church and a water tower, and every 40 km or so a city with tall blocks in the middle. Houses are simple
  boxes with pitched roofs. From far away a town shows as a grey-brown patch on the fields. At night the
  porch lights, street lamps and lit windows come on (Settings > Graphics > Runway and town lights).
- **Roads:** two-lane roads join each place to its nearest neighbours. They keep off the sea, steep slopes
  and the runways, and one leaves the main base's square for the nearest town.

Towns and missions stay apart: targets are put out in the open, and the forward strip is never built on a town.
Buildings are scenery: you fly through them, not into them.

## Mission replay

Every sortie is written down while you fly it, from the moment you pick the mission until the debrief. Then you
can watch it again from outside the jet: your bombs, rockets and missiles, the MiGs and your AIM-9s, the
helicopters, your wingman, the tanker, the gun firing, the blasts, and a line of text for each kill.

- **Watch it:** press **Square** on the debrief, or later pause while parked and pick **Watch the last sortie**.
- **Controls:** X plays and pauses, left and right jump 10 seconds, L and R jump a minute, the left stick winds
  through it, up and down change the speed (1/4 to 8 times), Square changes the camera (chase, orbit, fly-by,
  tower, wing, cinema), the right stick turns the chase and orbit cameras, Triangle hides the time bar, and
  Circle goes back. You can also tap the time bar and the buttons.
- **Marks on the time bar:** green for a kill, orange for a hit on you, red for a friendly hit.
- **Only the last one:** the replay is kept until the next sortie starts and isn't saved when you quit. Long
  sorties still fit: past 30 minutes it keeps fewer samples a second.

## Emergencies

Things can go wrong in the air: hits can start an engine fire or hole a hydraulic pipe, and
**Settings > Gameplay > Failures in flight** (Off, Rare, Often; Rare to start with) lets one thing
break by itself now and then. The ground crew fixes it all when they repair the jet.

- **Engine fire:** a warning tone and FIRE on the handle. Pull that engine's fire handle (glareshield):
  it shuts the engine's fuel off and fires the bottle. A fire left burning holes the hydraulics after
  a while and then spreads into the jet.
- **Hydraulics:** two systems, one pump on each engine. L HYD and R HYD light on the caution panel.
  With the left one gone: no speed brakes or nose wheel steering, weak brakes, and the gear handle
  does nothing. With the right one gone the wing stalls a little sooner.
- **Both gone:** the controls stick and the autopilot lets go. Flip **MAN REV** (flight controls panel,
  left console): cables and trim tabs move the controls again, slowly and only part of the way.
  On Easy flying it switches itself on.
- **Emergency gear:** pull **EMER** next to the gear handle and the gear falls down by its own weight.
  It can't come up again.

Training lesson 9 walks through all of it, from a fire to a landing on manual reversion.

## In trouble

- **Eject:** pull the yellow seat handle twice (look down in the cockpit), tap EJECT twice when the jet
  is badly hit or the engines are out, or pick Eject! in the pause menu. Steer the chute with the left
  stick. A rescue helicopter, Jolly 1, flies out from your base: walk to it and press X.
- **Belly landing:** touch down with the gear up, gently, and the jet slides to a stop on its belly.
  You walk away, and a new jet waits at the base. Too fast and it's a crash.

## Enemy jets

- **MiGs:** on some missions a pair of enemy MiGs comes at you, and AWACS (Magic) calls them out.
  They fire heat-seekers (your flares go out by themselves) and their cannon. To practise, pause in
  the air and pick "Practice: MiGs attack".
- **AIM-9:** press Triangle until AIM-9 is chosen, put a MiG inside the big circle, wait for the tone,
  and press Circle. The standard loadout carries two.
- **Gun:** a small ring with four ticks shows where your rounds will be at the MiG's range. Put it on
  the MiG and hold X.

## Targeting pod

- With a Maverick or a GBU-12 picked, tap the TGP screen in the cockpit to zoom it: it shows the pod's live picture, a grey heat camera where running vehicles glow white.
- Tap a vehicle in the picture to lock it, or turn the pod with the right stick. WIDE, NAR and ZOOM change the lens.
- With other weapons the pod screen shows its simple map picture, as before.

### AH-64D nose pod (TADS)

- The Apache's TADS/PNVS sensor is built into the nose, so it is always on the aircraft. It uses the same **TGP** page as the other aircraft.
- In the cockpit tap the left or right side screen to zoom it, then tap **TGP** in the top row of page buttons. The screen shows the live white-hot sensor view from the nose.
- Right stick slews the sensor. Tap a vehicle or the ground in the picture to lock or look there. Square locks or unlocks the vehicle in the cross with the master arm off.
- D-pad left/right zooms out and in; the WIDE, NAR and ZOOM buttons on the screen do the same. TRACK, LASER and BORE are on the left side buttons.
- Tap another page button in the top row (TAD, WPN, ENG, CDU) to go back to another MFD page. Tap outside the screen to close the zoomed screen.

## The 3D model

The A-10 is in Blender: see [models/README.md](models/README.md) for how to open
`models/a10/a10.blend`, change it and put it back in the game.

## Credits

- A-10 model: ["A-10 Thunderbolt II - Free"](https://skfb.ly/oLXBn) by bohmerang, licensed under
  [CC Attribution-NonCommercial-ShareAlike 4.0](http://creativecommons.org/licenses/by-nc-sa/4.0/).
  Remade for the PS Vita in a flat, low-poly style from its shapes (plain colours, split into moving parts).
  See [models/a10/LICENSE.md](models/a10/LICENSE.md) for what was changed and which files it covers.
  Because of that license, Warthog must not be sold.
