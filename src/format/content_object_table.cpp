// Written by tools/object_names/recover.py and grow.py: do not edit by hand.
// Recovered content object names, grouped by folder (docs/research/gw2-content-objects.md).
// "@code" starts the folder whose namespace row carries that code. A plain line is one name.
// "base<TAB>width<TAB>ranges" is a numbered run: base, then each number padded to width.
// A name is only a claim: it names the object whose stored code is its hash.
#include "castlemist/format/content_objects.h"
#include "castlemist/native/gw2model.hpp"

namespace castlemist::cschema {

std::string_view known_object_table() {
    static constexpr char table[] = R"cmobj(
@+/u1v
Buff Player is Blue
Buff Player is Green
Buff Player is Red
@+1i7q
Skin Exotic Luxon Axe
Skin Exotic Luxon Dagger
Skin Exotic Luxon Focus
Skin Exotic Luxon Greatsword
Skin Exotic Luxon Hammer
Skin Exotic Luxon Mace
Skin Exotic Luxon Pistol
Skin Exotic Luxon Rifle
Skin Exotic Luxon Scepter
Skin Exotic Luxon Shield
Skin Exotic Luxon Staff
Skin Exotic Luxon Sword
Skin Exotic Luxon Torch
Skin Exotic Luxon Warhorn
@+27JA
NavigationLinkDef 	2	2-24,26-38
NavigationNodeDef 	2	2-25
NavigationLinkDef
NavigationNodeDef
@+9oVw
Necromancer
@+ANRM
Krait Skin Blue
Krait Skin Red
Krait Skin Yellow
@+DN9c
Waterfall Thin 	2	1-3
Waterfall Thin Mist 	2	1-5
Waterfall Wall 	2	1-9
Waterfall Medium 21
Waterfall Medium Mist 06
@+HFZ3
PvP Season 22
@+Jo7r
Cave Ice 01
Cave Skritt 01
@+NP9H
Branded Minotaur Intelligence
@+ROTO
Cave 01
@+TyVp
Buff Gullet Got Dagger
Buff Gullet Got Greatsword
Buff Gullet Got Mace
Buff Gullet Got Sword
Buff Gullet Got Torch
@+WvIn
Cave 	2	1-8
Cave River 	2	1-4
@+YG/e
Clothing Executioner Boots
Clothing Executioner Coat
Clothing Executioner Gloves
Clothing Executioner Hat
Clothing Executioner Toy
Dye Exclusive Acid
Dye Exclusive Acrid
Dye Exclusive Algae
Dye Exclusive Caustic
Dye Exclusive Swampblack
Dye Exclusive Toxin
MTX Kasmeer Staff
Toxic Gloves Heavy
Toxic Gloves Light
Toxic Gloves Medium
Toxic Shoulder Heavy
Toxic Shoulder Light
Toxic Shoulder Medium
@+Yzaq
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@+Z+pn
Cave
Cave Skritt
@+Zqlm
Mini Guild Siege Golem Blue
Mini Guild Siege Golem Green
Mini Guild Siege Golem Red
@+euFg
Llama Ambient
@+hFxa
Trophy Event Alpine Dredge Helmet
Trophy Event Alpine Dredge Ore Raw
Trophy Event Alpine Dredge Ore Refined
Trophy Event Alpine Dredge Ore Unrefined
Trophy Event Alpine Durmand Priory Book
Trophy Event Alpine Durmand Priory Tablet
Trophy Event Alpine Dwarven Artifact
Trophy Event Alpine Lily Flower
Trophy Event Alpine Pungent Gladiolus Flower
Trophy Event Alpine Raven Egg
Trophy Event Alpine Speckled Frost Mushroom
Trophy Event Regrown Devourer Egg
Trophy Event Regrown Lashtail Devourer Egg
Trophy Event Regrown Yellow Gentian Flower
Trophy Event Valley Apple
Trophy Event Valley Forest Flower
Trophy Event Valley Old Wine Bottle
Trophy Event Valley Skale Egg
Trophy Event Valley Truffle
Trophy Event Wetland Baneberries
Trophy Event Wetland Giant Pearl
Trophy Event Wetland Inquest Golem Arm
Trophy Event Wetland Inquest Golem Body
Trophy Event Wetland Inquest Golem Leg
Trophy Event Wetland Inquest Golem Part
Trophy Event Wetland Raptor Egg
Trophy Event Wetland Sylvari Turret Seed
@+nGHQ
Cave 02
@+tQ6S
PvP Season 39
@+teKT
Paragon Elite
Paragon Heal
@+uaib
Forged Officer Dual Slice
@+vx7P
Cave 01
@+zMN7
Bandit Mace Skull Crack
Bandit Poisoner Equip Speargun
Bandit Rifle Equip Speargun
Bandit Saboteur Draw Keg
Bandit Saboteur Place Keg
Centaur Bow Barrage
Centaur Staff Impaling Spike
Centaur War Beast Double Slash
Dredge Mace Shield Bash
Dredge Staff Earthquake
Dredge Sword Uppercut
Dredge Weapon Aggro Buff
Dredge Weapon Species Buff
Giant Club Ground Slam
Giant Unarmed Shout
Giant Unarmed Stomp
Grawl Call Owl
Grawl Club Spin
Grawl Shield Counter
Hylek Blowdart Frost Breath
Hylek Blowdart Rapid Fire
Hylek Net Throw Net
Hylek Unarmed Fire Breath
Hylek Unarmed Stomp
Inquest Caltrops
Inquest Flanking Strike
Inquest Focus Dragon's Tooth
Inquest Focus Phoenix
Inquest Frost Rifle Turret
Inquest Golem Buff
Inquest Golem Repair
Inquest Hammer Banish
Inquest Hammer Ice Spike
Inquest Hammer Smash
Inquest Hammer Spin
Inquest Mace Ring of Earth
Inquest Shield Magnetic Aura
Inquest Thumper Turret
Inquest Wrench Throw
Jotun Axe Flex
Jotun Axe Kick
Jotun Axe Spinning Strikes
Jotun Axe Throw Axe
Jotun Greatsword Flurry
Jotun Greatsword Whirlwind
Jotun Sword Hilt Bash
Jotun Unarmed Kick
Jotun Unarmed Punch
Krait Javelin Caltrops
Krait Sword Tail Lash
Largos Harpoon Poison Swing
Largos Poison Lunge
Largos Signet of Healing
Nightmare Court Chaos Blast
Nightmare Court Chaos Bolt
Nightmare Court Entangle
Nightmare Court Hunter's Call
Nightmare Court Longbow Barrage
Nightmare Court Longbow Rapid Fire
Nightmare Court Longbow Shoot
Nightmare Court Shield Counter
Nightmare Court Tentacle Whip
Ogre Battle Standard Turret
Pirate Hammer Banish
Pirate Hammer Smash
Pirate Pistol Shoot
Skritt Crate Turret
Svanir Axe Boomerang
Svanir Axe Equip Harpoon
Svanir Bow Equip Speargun
Svanir Greatsword Equip Harpoon
Svanir Hammer Ice Leap
Svanir Hammer Leap
Svanir Staff Ice Shards
@//Ftn
Entangle Binding Roots
@/1U8d
NavigationLinkDef 	2	2-32,34-279
NavigationNodeDef 	2	2-29,31-219
NavigationLinkDef
NavigationNodeDef
@/2Cag
Fishing Rod Cast Line
Fishing Rod Reset Line
Fishing Rod Set Hook
@/2Fok
Toy Reward Transform Chak Drone
Toy Reward Transform Chak Slinger
Toy Reward Transform Chak Zapper
Toy Reward Transform Exalted Caster
Toy Reward Transform Mordrem Husk
Toy Reward Transform Mordrem Thrasher
@/2cft
Not Used
Not Used 02
Not Used 03
@/3sgD
WvW Glicko
WvW Glicko Display
WvW League Display
@/4ZEr
Bundle Event Valley Apple
Bundle Event Valley Fishing Pole
Bundle Event Valley Forest Flower
Bundle Event Valley Old Wine Bottle
Bundle Event Valley Pirate Powder Keg
Bundle Event Valley Pirate Shovel
Bundle Event Valley Quaggan Spear
Bundle Event Valley Rabbit
Bundle Event Valley Rabbit Held
Bundle Event Valley Troll Runestone
Bundle Event Valley Truffle
@/56Dk
Guild Progress PvP Summon 	1	2,8,18
Guild Progress PvP Win 02
Guild Progress PvP Win 03
Guild Progress PvP Win 1
@/7mZ4
Cinematic Devourer 	1	1-3
Cinematic Ogre 	1	1-5
Cinematic Crab
Cinematic Drake
Cinematic Shark
PR Bone Minion
PR Deer
PR Drowned Blue
PR Drowned Green
PR Drowned Red
PR Drowned Red Coral
PR Flame Legion
PR Giant
@/9luT
C4 Q1
@/9wOt
MapCinematic Achievement Alpine Slope
@/DRa1
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@/ILjN
Cave Ice
@/JSIK
PvP Season 20
@/OgxR
Inquest Cube Golem Unarmed
Inquest Cube Golem Unarmed Ranged
@/Sgw1
Affinity Desert Forged
Team Desert Forged
@/bW9z
Progress Achievement Desert Torment Mount Race
@/dnVo
Infinite Snow Svanir Breath
Infinite Snow Svanir Charge
Infinite Snow Svanir Maul
Infinite Snow Svanir Throw
MONSTER ONLY Infinite Snow Svanir Greatsword
@/f8mK
Amduat Point
Buloh
Forge
Fuller Cistern
Highland Thaw
Icespear's Shelf
Severed Breach
Shadow Cleft
Simurgh Timberland
The Toughstone
Truyere
@/hUC8
Birthday Heavy Boots Skin
Birthday Heavy Coat Skin
Birthday Heavy Gloves Skin
Birthday Heavy Helm Skin
Birthday Heavy Leggings Skin
Birthday Heavy Shoulders Skin
Birthday Light Boots Skin
Birthday Light Coat Skin
Birthday Light Gloves Skin
Birthday Light Helm Skin
Birthday Light Leggings Skin
Birthday Light Shoulders Skin
Birthday Medium Boots Skin
Birthday Medium Coat Skin
Birthday Medium Gloves Skin
Birthday Medium Helm Skin
Birthday Medium Leggings Skin
Birthday Medium Shoulders Skin
Skin Birthday Heavy Boots
Skin Birthday Heavy Coat
Skin Birthday Heavy Gloves
Skin Birthday Heavy Helm
Skin Birthday Heavy Leggings
Skin Birthday Heavy Shoulders
Skin Birthday Light Boots
Skin Birthday Light Coat
Skin Birthday Light Gloves
Skin Birthday Light Helm
Skin Birthday Light Leggings
Skin Birthday Light Shoulders
Skin Birthday Medium Boots
Skin Birthday Medium Coat
Skin Birthday Medium Gloves
Skin Birthday Medium Helm
Skin Birthday Medium Leggings
Skin Birthday Medium Shoulders
@/kmZQ
Decoration Rug 	2	1-3
Decoration Rug Roll 01
Item Mini Branded Riftcrawler
Item Mini Branded Riftstalker
Item Mini Ghost Snaff
Item Mini Zafirah
@/v8G5
Proficiency Elementalist Air Attunement
Proficiency Elementalist Earth Attunement
Proficiency Elementalist Fire Attunement
Proficiency Elementalist Hammer
Proficiency Elementalist Pistol
Proficiency Elementalist Sword
Proficiency Elementalist Torch
Proficiency Elementalist Warhorn
Proficiency Elementalist Water Attunement
@/ytK2
MapCinematic Achievement Wetland Grotto
@03WbG
Mini Pet Aurene Hatchling
Mini Pet Bloodstone Elemental
Mini Pet Chicken
Mini Pet Hablion
Mini Pet Holographic Taimi
Mini Pet Jade Construct
Mini Pet Lava Elemental
Mini Pet Owl Griffon Hatchling
Mini Pet Quaggan Arctic
Mini Pet Rolling Devil
@05MJ8
Clothing Cook Boots
Clothing Cook Coat
Clothing Cook Gloves
Clothing Cook Hat
Clothing Cook Leggings
Clothing Witches Boots
Clothing Witches Coat
Clothing Witches Gloves
Clothing Witches Hat
@06C+U
PvP Season 17
@06K4r
Bundle - Bone
Bundle - Recharger
Bundle - Tranquilizer Rifle
Bundle Dungeon Dragon Cannon Controller
Bundle Dwayna's Tear
@0Egzf
Chatter Gold Player Asura Female
Chatter Gold Player Asura Male
Chatter Gold Player Human Female
Chatter Gold Player Human Male
Chatter Gold Player Norn Female
Chatter Gold Player Norn Male
Chatter Gold Player Sylvari Female
Chatter Gold Player Sylvari Male
@0GuJ6
HealTest_DW
RangedAttackTest_DW
@0J4Dr
Gw2
@0NCTB
NavigationLinkDef 	2	2-24,26-38
NavigationNodeDef 	2	2-25
NavigationLinkDef
NavigationNodeDef
@0SpOW
C1 Q1 Asura
C1 Q1 Charr
C1 Q1 Human
C1 Q1 Norn
C1 Q1 Sylvari
C3 Q3 Human
C3 Q5 Human
C3 Q7 Human
C3 Q9 Human
C4 Q1
C7 Q5
@0V+HS
MONSTER ONLY Event Cow Transform
MONSTER ONLY Event Range Ice Leap Transform
@0Zyw/
Cave 01
@0aRfQ
Dye Baby Blue
Dye Blue Steel
Dye Ghost
Dye Lapis
Dye Powder Blue
Dye Resolution
Dye Valor
Dye Zaffre
@0cG7I
C2 Q1 Asura Weather
C2 Q2 Asura Weather
C2 Q4 Asura Weather
@0drO5
Birthday Year 	2	1-20
@0fMaH
Skin Stone Summit Boots Heavy
Skin Stone Summit Boots Light
Skin Stone Summit Boots Medium
Skin Stone Summit Gloves Heavy
Skin Stone Summit Gloves Light
Skin Stone Summit Gloves Medium
Skin Stone Summit Helm Heavy
Skin Stone Summit Helm Light
Skin Stone Summit Helm Medium
Skin Stone Summit Shoulder Heavy
Skin Stone Summit Shoulder Light
Skin Stone Summit Shoulder Medium
@0fZ3H
Cave 01
Cave Ice 01
@0jCbq
Skin Lightborne Axe
Skin Lightborne Dagger
Skin Lightborne Focus
Skin Lightborne Greatsword
Skin Lightborne Hammer
Skin Lightborne Mace
Skin Lightborne Pistol
Skin Lightborne Rifle
Skin Lightborne Scepter
Skin Lightborne Shield
Skin Lightborne Spear
Skin Lightborne Staff
Skin Lightborne Sword
Skin Lightborne Torch
Skin Lightborne Warhorn
@0onUN
Mists
Tyria
@0tUTY
Prairie Dog Ambient
@0wtC6
Harpy Bow Rapid Fire
Harpy Sword Matriarch Summon
Harpy Sword Matriarch Wing Buffet
@0yDdQ
Buff Do Not Leash
@13Mrf
Location Camera 	2	1-10
@14x9/
GliderSkin MTX Glider Cryomancer
Item MTX Glider Cryomancer
@1KdQ/
DELETE 	2	1-4
@1Om3N
Summoned Mordrem Husk
Summoned Mordrem Wolf
@1PYj6
Flame Light Boots
Flame Light Coat
Flame Light Gloves
Flame Light Leggings
Flame Light Shoulders
@1T51K
Recipe Paint Brush
Trophy Cactus Flower
Trophy Paint Base
Trophy Paint Brush
@1UwiX
Buff Holosmith Axe
Buff Holosmith Greatsword
Buff Holosmith Hammer
Buff Holosmith Mace
Buff Holosmith Rifle
Buff Holosmith Staff
Buff Holosmith Sword
@1YC55
Gadget Raid Emboldened Mote
@1aw7m
PvP Starter Elementalist Boots
PvP Starter Elementalist Coat
PvP Starter Elementalist Gloves
PvP Starter Elementalist Helm
PvP Starter Elementalist Leggings
PvP Starter Elementalist Shoulders
PvP Starter Engineer Boots
PvP Starter Engineer Coat
PvP Starter Engineer Gloves
PvP Starter Engineer Helm
PvP Starter Engineer Leggings
PvP Starter Engineer Shoulders
PvP Starter Guardian Boots
PvP Starter Guardian Coat
PvP Starter Guardian Gloves
PvP Starter Guardian Helm
PvP Starter Guardian Leggings
PvP Starter Guardian Shoulders
PvP Starter Mesmer Boots
PvP Starter Mesmer Coat
PvP Starter Mesmer Gloves
PvP Starter Mesmer Helm
PvP Starter Mesmer Leggings
PvP Starter Mesmer Shoulders
PvP Starter Necromancer Boots
PvP Starter Necromancer Coat
PvP Starter Necromancer Gloves
PvP Starter Necromancer Helm
PvP Starter Necromancer Leggings
PvP Starter Necromancer Shoulders
PvP Starter Ranger Boots
PvP Starter Ranger Coat
PvP Starter Ranger Gloves
PvP Starter Ranger Helm
PvP Starter Ranger Leggings
PvP Starter Ranger Shoulders
PvP Starter Thief Boots
PvP Starter Thief Coat
PvP Starter Thief Gloves
PvP Starter Thief Helm
PvP Starter Thief Leggings
PvP Starter Thief Shoulders
PvP Starter Warrior Boots
PvP Starter Warrior Coat
PvP Starter Warrior Gloves
PvP Starter Warrior Helm
PvP Starter Warrior Leggings
PvP Starter Warrior Shoulders
PvP Underwater Mask Heavy
PvP Underwater Mask Light
PvP Underwater Mask Medium
@1ckO6
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@1iALx
Assassin Target
Assassin Transform Buff
Buff Bar Brawl
Keg Brawl Charge
Keg Brawl Charge Kick
Keg Brawl Transform Buff
Keg Brawl Unarmed Punch
Keg Brawl Unarmed Stomp
@1jKV9
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@1kDf1
Mad King Tower
@1nt27
Toy MTX Chair Desert King Throne
Toy MTX Chair Festive Harvest
Toy MTX Chair Night Watch Stool
@1rdWA
Cave 01
Cave 02
@1yL5Y
Mantle Axe
Mantle Mace
Mantle Shield
Mantle Staff
@2/bFW
Trophy Draconic Tribute
Trophy Gift of Cantha
Trophy Gift of New Kaineng City
Trophy Gift of Research
@20HDo
Elementalist_Generic_01
Engineer_Generic_01
Guardian_Generic_01
Mesmer_Generic_01
Ranger_Generic_01
Thief_Generic_01
Warrior_Generic_01
@22hPU
Dye Exclusive Abyssal Depths
Dye Exclusive Abyssal Flame
Dye Exclusive Abyssal Ridge
Dye Exclusive Abyssal Rose
Dye Exclusive Abyssal Sun
Dye Exclusive Abyssal Twilight
@24EmJ
Dye Exclusive Highlands
Dye Exclusive Mesa
Dye Exclusive Oasis
Dye Exclusive Ruin
Dye Exclusive Sandstorm
Dye Exclusive Sulfur
@2Aa1n
Encumbered Buff
@2C1a2
Jungle Point 	1	111-129,137-140
@2Dua8
MONSTER ONLY Eagle Svanir Axe
MONSTER ONLY Eagle Svanir Bow
MONSTER ONLY Eagle Svanir Greatsword
MONSTER ONLY Eagle Svanir Hammer
MONSTER ONLY Eagle Svanir Staff
@2EL81
Lunar Choya Dog
Lunar Dog
Lunar Dragon
Lunar Horse
Lunar Pig
Lunar Rabbit
Lunar Rat
Lunar Rooster
Lunar Tiger
@2FWFo
MapCinematic Achievement Valley Settlement
@2Hq0/
Skin Wrath of Ignaxious Mace
@2NTRU
Skin Industrial Tools Axe
Skin Industrial Tools Dagger
Skin Industrial Tools Focus
Skin Industrial Tools Greatsword
Skin Industrial Tools Hammer
Skin Industrial Tools Mace
Skin Industrial Tools Pistol
Skin Industrial Tools Rifle
Skin Industrial Tools Scepter
Skin Industrial Tools Shield
Skin Industrial Tools Spear
Skin Industrial Tools Staff
Skin Industrial Tools Sword
Skin Industrial Tools Torch
Skin Industrial Tools Warhorn
@2PdNm
Buff Limit Decisions
@2QJeT
Cave River 01
Cave River 02
@2QVtu
Void Pit 	2	1-6
@2Zw04
Courtyard Score Large
Courtyard Score Medium
Courtyard Score Small
Jotun
Svanir
@2ZyuD
Ranger Spear 	1	2-5
@2aZS7
Necromancer Blood Magic
Necromancer Curses
Necromancer Death Magic
Necromancer Harbinger
Necromancer Reaper
Necromancer Ritualist
Necromancer Scourge
Necromancer Soul Reaping
Necromancer Spite
@2c61d
Bundle Dwayna's Tear
Dragon - Recharger
Dragon - Rifle
Nightmare Court Hammer
Nightmare Whip
@2cWFS
Skin Chromatic Resin Axe
Skin Chromatic Resin Dagger
Skin Chromatic Resin Focus
Skin Chromatic Resin Greatsword
Skin Chromatic Resin Hammer
Skin Chromatic Resin Mace
Skin Chromatic Resin Pistol
Skin Chromatic Resin Rifle
Skin Chromatic Resin Scepter
Skin Chromatic Resin Shield
Skin Chromatic Resin Spear
Skin Chromatic Resin Staff
Skin Chromatic Resin Sword
Skin Chromatic Resin Torch
Skin Chromatic Resin Warhorn
@2jGr8
Buff Toxic Bacon
Buff Transform Toxic Bacon
@2ur1x
Bundle Desert Oasis Makeshift Bow
Bundle Desert Oasis Makeshift Hammer
Bundle Desert Oasis Makeshift Shield
Bundle Desert Oasis Training Bow
Bundle Desert Oasis Training Hammer
Bundle Desert Oasis Training Shield
@2zE5z
Peacemaker Scepter
Peacemaker Scepter Trident
Peacemaker Staff
@30wLU
Wood Bridge 	2	1-4
@32xuQ
Lunatic Inquisition Pill
@34zti
Mini Jade Forest Jade Brotherhood Junker
Mini Jade Forest Speaker Ritualist
Mini Jade Forest Wallow
Mini Jade Isles Kappa
Mini Jade Isles Naga Wavecaller
@3BJOW
NavigationLinkDef
NavigationNodeDef
NavigationNodeDef 02
@3JpZq
DEPRECATED
@3N720
Skin Fishing Rod Bamboo
Skin Fishing Rod Spiritwood
Skin Fishing Rod Striped
@3Nhis
Dye Exclusive Arcane
Dye Exclusive Branded
Dye Exclusive Brandstorm
Dye Exclusive Crystal
Dye Exclusive Fear
Dye Exclusive Shattered
@3T0Oo
Mesmer
@3UvOj
Test Role 	1	1-3
AA
Beigarth
Caithe
Caudecus
Chicken
Countess Anise
Dog
Eir
Faolain
Forgal
Gixx
Gorr
Knut Whitebear
Kudu
Logan Thackeray
Miyani
Ogden Stonehealer
Queen Jennah
Rytlock Brimstone
Sieran
The Pale Tree
Trahearne
Tybalt Leftpaw
Zojja
Zommoros
@3Wdfe
Marker Desert Griffon Roost
@3ayOE
Cliff Enclave 	2	1-3
Snakes 	2	1-4
@3cXg4
C3 Q1 Norn
C3 Q3 Norn
C3 Q5 Norn
C3 Q7 Norn
@3i6Vr
Guard Rifle
Guard Shield
Lionguard Hammer Spear
Lionguard Mace
Lionguard Pistol
Lionguard Scepter
Lionguard Scepter Trident
Mini Boss Thief Dagger
Mini Boss Thief Pistol
Mini Boss Thief Sword
Mini Boss Warrior Greatsword
Mini Boss Warrior Hammer
Mini Boss Warrior Shield
Mini Boss Warrior Spear
Mini Boss Warrior Sword
Mini Boss Warrior Warhorn
NPC Bow
NPC Dagger
NPC Hammer
NPC Pistol
NPC Rifle
NPC Rock
NPC Scepter
NPC Staff
NPC Sword
NPC Warhorn
Norn Hunter Bow
Norn Hunter Spear
Norn NPC Bear Form
Norn NPC Bear Shaman
Norn NPC Leopard Form
Norn NPC Leopard Shaman
Norn NPC Raven Form
Norn NPC Raven Shaman
Norn NPC Wolf Form
Norn NPC Wolf Shaman
Norn Warrior Axe
Norn Warrior Hammer
Norn Warrior Hammer Spear
Priory Bow
Priory Dagger
Priory Pistol
Priory Staff
Seraph Bow
Seraph Sword
Vigil Greatsword
Vigil Sword
@3kcsd
Cliff Enclave 	2	1-3
Snakes 	2	1-4
@3y/AW
Team WvW Mists Arena Blue
Team WvW Mists Arena Green
Team WvW Mists Arena Red
@44A4h
MapCinematic Achievement Alpine Glacier
@47oB4
Mini Pet Molten Firestorm
Mini Pet Tequatl
@49Qex
Bomb
Pig Food
QA Vigil Heavy Boots
QA Vigil Heavy Coat
QA Vigil Heavy Gloves
QA Vigil Heavy Helm
QA Vigil Heavy Leggings
QA Vigil Heavy Shoulders
Test Greatsword lvl 100
Test Item
Test Steady Axe
Test Steady Dagger
Test Steady Focus
Test Steady Greatsword
Test Steady Hammer
Test Steady Mace
Test Steady Pistol
Test Steady Rifle
Test Steady Scepter
Test Steady Shield
Test Steady Staff
Test Steady Sword
Test Steady Torch
Test Steady Warhorn
@4Aw7g
Buff Awakened Pinned
@4Ef4y
Lurk Beetle
Lurk Dredge
Lurk Fade
Lurk Fade Lurk
Lurk Griffon
Lurk Grub
Lurk Harpy
Lurk Jungle Husk
Lurk Skelk
Lurk Skritt
Unlurk Beetle
Unlurk Bird
Unlurk Bristleback
Unlurk Dredge
Unlurk Fade
Unlurk Fade 03
Unlurk Fade 04
Unlurk Fade Unlurk
Unlurk Firestorm
Unlurk Golem
Unlurk Griffon
Unlurk Grub
Unlurk Harpy
Unlurk Jungle Husk
Unlurk Jungle Wolf
Unlurk Magic
Unlurk Magic Fade
Unlurk Rock Dog
Unlurk Skelk
Unlurk Skritt
Unlurk Spider
Unlurk Stone Summit
Unlurk Undead Chicken
Unlurk Undead Drake
Unlurk Undead Giant
Unlurk Undead Giant Spider
Unlurk Undead Wraith
@4FkSc
Arid Sandcastle Territory 	2	1-7
Jade Deep P	2	1-7
Super Adventure Box World 	2	1-3
Alpine Crest Valley
Alpine Glacier Glacier
Alpine Glacier Sound North
Alpine Glacier Sound Northwest
Alpine Glacier Sound Slope
Alpine Glacier Sound South
Alpine Glacier Sound West
Alpine Powder Slope
Alpine Powder Valley
Alpine Slope Griffon
Desert Palace DEPRECATED 01
Desert River Augury Rock
Dragon Ball Arena
Mad King Tower
PvP Conquest Coast
PvP Conquest Coliseum
PvP Conquest Forest
Regrown Ashford Wall
Regrown Brand Brand South
Regrown Brand Wall
Regrown Citadel Arena
Regrown Range Wall
Risen Cliff Bay East
Risen Cliff Bay North
Risen Cliff Bay West
Risen Cliff Cliff
Sky Vault
Super Adventure Box Hub
Valley Arch Battle Bay East
Valley Arch Battle Bay West
Valley Arch Battle East
Valley Arch Battle North
Valley Arch Battle South
Valley Arch Bay East
Valley Arch Bay West
Valley Claw Bay West
Valley Coast Forest
Valley Hill Cliff
Valley Hill Forest
Wetland Bayou Bay North
Wetland Bayou Hill
Wetland Bayou Jungle
Wetland Cape Bay East
Wetland Cape Bay North
Wetland Cape Bay West
@4GSxD
Bundle Event Regrown Range Flamethrower
@4IgOk
Unlurk Infinite Molten Berserker
Unlurk Infinite Molten Firestorm
@4Kb1m
Bundle Ancient Ascalonian Tome
Bundle Med Kit
Bundle Ogre Food Pot
Bundle Ogre Pet Horn
Bundle Power Matrix
@4LQL0
MapCinematic Achievement Regrown Flame
@4MQEO
Bang Trainer Elementalist
Bang Trainer Engineer
Bang Trainer Guardian
Bang Trainer Mesmer
Bang Trainer Necromancer
Bang Trainer Ranger
Bang Trainer Thief
Bang Trainer Warrior
Common Marker Blue Base
Common Marker Blue Flag
Common Marker Red Base
Common Marker Red Flag
Common Marker White Base
Common Marker White Flag
Marker Buried Treasure
Marker Chest
Marker Guild Member
Marker Instance Entry
Marker Sub Region Checked
Marker Trainer Collections
Marker Trainer Commander
Marker Trainer Elementalist
Marker Trainer Engineer
Marker Trainer Guardian
Marker Trainer Mesmer
Marker Trainer Necromancer
Marker Trainer Ranger
Marker Trainer Thief
Marker Trainer Warrior
Mystic Forge Marker
Service Bank
Waypoint
@4U1yv
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@4Zluk
Unused Palette 	2	1-4
@4cpiV
Cave 01
@4dC17
Revenant Legendary Entity Stance
@4flsE
DELETE
DELETE ME
@4fvjm
AchievementCategory Bonus Event Fractal Rush
MapCinematic Bonus Fractal Rush
@4gZrU
Mini Pet Reef Drake
Mini Pet Reef Karka
Mini Pet Reef Karka Hatchlings
Mini Pet Reef Rider
@4ioQw
QA Quaggan Arctic
@4jLTV
Thief
@4mXbG
MONSTER ONLY Mushroom Bomber Unarmed
MONSTER ONLY Mushroom Charger Unarmed
MONSTER ONLY Mushroom Defender Unarmed
MONSTER ONLY Mushroom King
MONSTER ONLY Mushroom Queen
MONSTER ONLY Mushroom Soldier Unarmed
MONSTER ONLY Mushroom Spike Thrower Unarmed
@4qTdR
Summoned Awakened Mummy
@4rY90
Bundle Common Axe
Bundle Common Bone
Bundle Common Branch
Bundle Common Cattle Prod
Bundle Common Chain
Bundle Common Club
Bundle Common Coral Shard
Bundle Common Cow Pie
Bundle Common Crystal Shard
Bundle Common Egg
Bundle Common Egg Drake
Bundle Common Egg Skale
Bundle Common Elixir of Heroes
Bundle Common Feathers
Bundle Common Frying Pan
Bundle Common Gear
Bundle Common Gunk
Bundle Common Hammer
Bundle Common Ice Shard
Bundle Common Lava Rock
Bundle Common Mace
Bundle Common Oakheart Branch
Bundle Common Pinesoul Branch
Bundle Common Rifle
Bundle Common Rock
Bundle Common Rusty Scrap
Bundle Common Scale
Bundle Common Scepter
Bundle Common Seed Pod
Bundle Common Shovel
Bundle Common Skull
Bundle Common Spider Web
Bundle Common Staff
Bundle Common Tentacle
Bundle Common Tooth
Bundle Common Torch
Bundle Common Tuft of Hair
Bundle Common Venom Sack
Bundle Common Vine
Bundle Common Wooden Sword
Bundle Thief Axe
Bundle Thief Bone
Bundle Thief Branch
Bundle Thief Chain
Bundle Thief Club
Bundle Thief Coral Shard
Bundle Thief Crystal Shard
Bundle Thief Egg
Bundle Thief Essence Sap
Bundle Thief Feathers
Bundle Thief Gear
Bundle Thief Gunk
Bundle Thief Hammer
Bundle Thief Ice Shard
Bundle Thief Lava Rock
Bundle Thief Mace
Bundle Thief Rifle
Bundle Thief Rock
Bundle Thief Rusty Scrap
Bundle Thief Scale
Bundle Thief Scepter
Bundle Thief Seed Pod
Bundle Thief Skull
Bundle Thief Staff
Bundle Thief Tentacle
Bundle Thief Tooth
Bundle Thief Torch
Bundle Thief Tuft of Hair
Bundle Thief Venom Sack
Bundle Thief Vine
@4vsXv
Desert Djinn Air
Desert Djinn Earth
Desert Djinn Fire
Desert Djinn Water
Desert Harpy
Desert Iboga
Desert Jacaranda
Desert Sand Eel
Desert Sand Shark
@4xFEd
Dye Exclusive Blue Orchid
Dye Exclusive Glint's Ambition
Dye Exclusive Glint's Crystal
Dye Exclusive Glint's Isolation
Dye Exclusive Glint's Purview
Dye Exclusive Glint's Rebellion
Dye Exclusive Glint's Sanctuary
Dye Exclusive Golden Lion
Dye Exclusive Imperial Gold
Dye Exclusive Imperial Red
Dye Exclusive Magenta
Dye Exclusive Shadow Abyss
Dye Exclusive Shadow Blue
Dye Exclusive Shadow Green
Dye Exclusive Shadow Magenta
Dye Exclusive Shadow Orange
Dye Exclusive Shadow Purple
Dye Exclusive Shadow Red
Dye Exclusive Shadow Turquoise
Dye Exclusive Shadow Violet
Dye Exclusive Shadow Yellow
@4yYZn
Jungle Point 	1	199-204
@50f67
Marker Activity Southsun Survival
@50x3G
Unused
@52WbZ
Illusion
@52dX/
QA Stage Omega Heavy Boots
QA Stage Omega Heavy Coat
QA Stage Omega Heavy Gloves
QA Stage Omega Heavy Helm
QA Stage Omega Heavy Leggings
QA Stage Omega Heavy Shoulders
QA Stage Omega Light Boots
QA Stage Omega Light Coat
QA Stage Omega Light Gloves
QA Stage Omega Light Helm
QA Stage Omega Light Leggings
QA Stage Omega Light Shoulders
QA Stage Omega Medium Boots
QA Stage Omega Medium Coat
QA Stage Omega Medium Gloves
QA Stage Omega Medium Helm
QA Stage Omega Medium Leggings
QA Stage Omega Medium Shoulders
@52gCB
Cave Ice 01
@553Gx
Effect Glider Parasail
Effect Glider Parasail Asura
Effect Glider Parasail Charr
Effect Glider Parasail Norn
GliderSkin MTX Glider Parasail
Item MTX Glider Parasail
@55Ai6
NavigationLinkDef 	2	2-63
NavigationNodeDef 	2	2-48
NavigationLinkDef
NavigationNodeDef
@56h80
Mini Pet WvW Catmander Blue
Mini Pet WvW Catmander Yellow
Mini Pet WvW Dolyak
@58r3F
Item MTX Glider Alchemist
@5C88v
Complex Story
@5CFMd
Skin Desert Dwarven Axe
Skin Desert Dwarven Dagger
Skin Desert Dwarven Hammer
Skin Desert Dwarven Shield
Skin Desert Dwarven Staff
@5HsBI
MapCinematic Achievement Regrown Citadel
@5I99l
Bloomhunger Swipe 	2	1-4
@5LX7e
Cave 03
@5MKFc
Skin Exotic Tenebral Ward Heavy Boots
Skin Exotic Tenebral Ward Heavy Chest
Skin Exotic Tenebral Ward Heavy Gloves
Skin Exotic Tenebral Ward Heavy Helm
Skin Exotic Tenebral Ward Heavy Leggings
Skin Exotic Tenebral Ward Heavy Shoulders
Skin Exotic Tenebral Ward Light Boots
Skin Exotic Tenebral Ward Light Chest
Skin Exotic Tenebral Ward Light Gloves
Skin Exotic Tenebral Ward Light Helm
Skin Exotic Tenebral Ward Light Leggings
Skin Exotic Tenebral Ward Light Shoulders
Skin Exotic Tenebral Ward Medium Boots
Skin Exotic Tenebral Ward Medium Chest
Skin Exotic Tenebral Ward Medium Gloves
Skin Exotic Tenebral Ward Medium Helm
Skin Exotic Tenebral Ward Medium Leggings
Skin Exotic Tenebral Ward Medium Shoulders
@5N7rn
Item Mini Desert Agent Kito
Item Mini Desert Archon Iberu
Item Mini Desert Dunkoro
Item Mini Desert Primeval Dahlah
Item Mini Desert Primeval Nadijeh
Item Mini Desert Primeval Nahlah
Item Mini Desert Primeval Wasi
Item Mini Desert Zalambur
@5NMiR
Cave 01
Cave 02
@5PnvQ
Cave 01
@5Swfh
Norn Bear Leap
Norn Bear Maul
Norn Bear Sweep
@5Vz0w
Dye Amenity
Dye Fling
Dye Onset
Dye Perseverance
Dye Prosperity
Dye Recall
@5ZaOO
Buff Reaper Utility 	2	1-10
Reaper Utility 	2	1-10
Buff Reaper Elite
Buff Reaper Heal
Reaper Elite
Reaper Heal
@5Zcn8
PvP Season 27
@5bLjt
Achievement Explorer Desert Oasis
Achievement Explorer Desert Palace
Achievement Explorer Desert River
Achievement Explorer Desert Torment
@5eDob
Sky Dream
Sky Rise
Sky Spire
Sky Tower
Sky Vault
@5f/o/
Destroyer Crab Flame Breath
Destroyer Crab Lava Font
Destroyer Harpy Sword Slash
Destroyer Troll Shout
Destroyer Troll Summon Crablings
Norn NPC Bear Form
Norn NPC Raven Form
Norn NPC Snow Leopard Form
Norn NPC Wolf Form
@5fkp1
Desert Dragonfall
@5hRWi
Trophy Renown Regrown Skale Egg
Trophy Renown Valley Headland Chicken Feed
Trophy Renown Valley Headland Whetstone
Trophy Renown Valley Pirate Artifact
Trophy Renown Wetland Glade Treasure
Trophy Renown Wetland Grotto Bandit Documents
Trophy Renown Wetland Grotto Green Stinkhorn
Trophy Renown Wetland Grotto Seraph Supplies
@5l+sI
Sky Tower 	1	0-3
@5lsP1
Cave 01
Cave Ice 01
Cave Ice 02
Cave Machine 01
@5lzN9
Skill Awakened Mordant Crescent Desiccation
@5m6DH
Skin Exotic Astral Ward Heavy Boots
Skin Exotic Astral Ward Heavy Coat
Skin Exotic Astral Ward Heavy Gloves
Skin Exotic Astral Ward Heavy Helm
Skin Exotic Astral Ward Heavy Leggings
Skin Exotic Astral Ward Heavy Shoulders
Skin Exotic Astral Ward Light Boots
Skin Exotic Astral Ward Light Coat
Skin Exotic Astral Ward Light Gloves
Skin Exotic Astral Ward Light Helm
Skin Exotic Astral Ward Light Leggings
Skin Exotic Astral Ward Light Shoulders
Skin Exotic Astral Ward Medium Boots
Skin Exotic Astral Ward Medium Coat
Skin Exotic Astral Ward Medium Gloves
Skin Exotic Astral Ward Medium Helm
Skin Exotic Astral Ward Medium Leggings
Skin Exotic Astral Ward Medium Shoulders
@5sdWO
Mount Chair Jade Throne
@5v+Wy
Transform Risen Shore Crab
Transform Risen Shore Drake
Transform Risen Shore Moa
@5vPr3
Proficiency Guardian Axe
Proficiency Guardian Dagger
Proficiency Guardian Pistol
Proficiency Guardian Sword
@6+zCP
Ranger Utility Glyph Glyph of Alignment
Ranger Utility Glyph of Equality
Ranger Utility Glyph of the Tides
Ranger Utility Glyph of the Tides Pull
@61q9G
Mount Skimmer Mount NPC
@65Bk9
Transform Gliding
@66I/r
Dragon - Coral Axe
Dragon - Coral Dagger
Dragon - Coral Greatsword
Dragon - Coral Scepter
Dragon - Coral Staff
Dragon - Coral Warhorn
@68Hbh
Video Team 	1	1-3
Mini Pet
Mini Pet 01
Mini Pet 02
Player
@69fWz
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@6Bw12
Bells Rung
Boons Applied Self
Boons Removed
Cannon Hits
Capture Pulse
Catapults Killed
Channel Hero
Commune Successes
Conditions Applied
Conditions Removed Allies
Conditions Removed Self
Damage Dealt
Damage Dealt Condition
Damage Received
Damage Received Condition
Door Destroyed
Flags Scored
Get Supply
Headquarters Destroyed
Healing Self
Objective Assaulter
Objective Defender
Objective Neutralizer
Points Captured
Resurrect Lord
Skirmisher
Spend Supply
Spirits Ascended
Towers Destroyed
Trebuchet Hits
Zombie Kills
@6Hmw8
Buff Mount Skimmer
@6W8qO
Arch Kiel Office
Citadel Ash Tribune
Citadel Blood Tribune
Citadel Command
Complex Council
Complex Home
Complex Home Eye
Divinity Throne
Grove Home
Grove Home Eye
Grove Tree
Risen Trinity
@6XeAn
Dye Arcane
Dye Branded
Dye Brandstorm
Dye Crystal
Dye Fear
Dye Shattered
@6YQDF
Camera 01
Location Camera 01
@6Zmpm
UI Adventures
@6cLE2
Item MTX Glider Etherbound
@6eZDl
Transformation SAB Asura
Transformation SAB Asura Sword
Transformation SAB Charr
Transformation SAB Charr Sword
Transformation SAB Human
Transformation SAB Human Sword
Transformation SAB Norn
Transformation SAB Norn Sword
Transformation SAB Sylvari
Transformation SAB Sylvari Sword
@6gOkD
Army Awakened
Army Branded
Army Djinn
Army Forged
@6gWaW
Achievement Roller Beetle Training Gold
Achievement Roller Beetle Training Silver
@6i0SZ
Proficiency Thief Axe
Proficiency Thief Rifle
Proficiency Thief Scepter
Proficiency Thief Staff
@6jmXO
Cave 	2	1-3
@6nQyG
MapCinematic Achievement Alpine Snowline
@6oDxM
WvW Supply Site
@6oHo3
InstanceEntry Alpine Delves
UNUSED InstanceEntry
@6uPOC
Item MTX Glider Branded Glider
@6v+GU
Cinematic Test Axe
Cinematic Test Bow
Cinematic Test Rifle
Cinematic Test Shield
Cinematic Test Staff
Cinematic Test Sword
Cinematic Weapon Jotun Axe
Cinematic Weapon Jotun Bow
Cinematic Weapon Sword Charr
Cinematic Weapon Sword Ebon Vanguard
Cinematic Weapon Sword Ebon Vanguard 2
@6zupS
NavigationLinkDef 	2	2-40
NavigationNodeDef 	2	2-27
NavigationLinkDef
NavigationNodeDef
@71/ie
AchievementCategory Jade City
AchievementCategory Jade Daily
AchievementCategory Jade Forest
AchievementCategory Jade Hub
AchievementCategory Jade Isles
AchievementCategory Jade Sea
AchievementCategory Jade Specializations
@74ZPi
Skin Clothing Blacksmith Boots
Skin Clothing Blacksmith Coat
Skin Clothing Blacksmith Gloves
Skin Clothing Blacksmith Leggings
Skin Clothing Cook Boots
Skin Clothing Cook Coat
Skin Clothing Cook Gloves
Skin Clothing Cook Hat
Skin Clothing Cook Leggings
Skin Clothing Default Boots
Skin Clothing Default Coat
Skin Clothing Default Leggings
Skin Clothing Executioner Boots
Skin Clothing Executioner Coat
Skin Clothing Executioner Gloves
Skin Clothing Executioner Hat
Skin Clothing Executioner Leggings
Skin Clothing Pirate Boots
Skin Clothing Pirate Coat
Skin Clothing Pirate Gloves
Skin Clothing Pirate Hat
Skin Clothing Pirate Leggings
Skin Clothing Witches Boots
Skin Clothing Witches Coat
Skin Clothing Witches Gloves
Skin Clothing Witches Hat
Skin Placeholder Heavy Boots
Skin Placeholder Heavy Coat
Skin Placeholder Heavy Gloves
Skin Placeholder Heavy Leggings
Skin Placeholder Light Boots
Skin Placeholder Light Coat
Skin Placeholder Light Gloves
Skin Placeholder Light Leggings
Skin Placeholder Medium Boots
Skin Placeholder Medium Coat
Skin Placeholder Medium Gloves
Skin Placeholder Medium Leggings
Skin Scarlet Shoulder Heavy
Skin Scarlet Shoulder Light
Skin Scarlet Shoulder Medium
@75ztu
Legendary Gift of Craftsmanship
@78QGZ
Skin Halloween Candy Core Axe
Skin Halloween Candy Core Dagger
Skin Halloween Candy Core Focus
Skin Halloween Candy Core Greatsword
Skin Halloween Candy Core Hammer
Skin Halloween Candy Core Longbow
Skin Halloween Candy Core Mace
Skin Halloween Candy Core Pistol
Skin Halloween Candy Core Rifle
Skin Halloween Candy Core Scepter
Skin Halloween Candy Core Shield
Skin Halloween Candy Core Spear
Skin Halloween Candy Core Staff
Skin Halloween Candy Core Sword
Skin Halloween Candy Core Torch
Skin Halloween Candy Core Warhorn
Skin Halloween Fog Machine Axe
Skin Halloween Fog Machine Dagger
Skin Halloween Fog Machine Focus
Skin Halloween Fog Machine Greatsword
Skin Halloween Fog Machine Hammer
Skin Halloween Fog Machine Longbow
Skin Halloween Fog Machine Mace
Skin Halloween Fog Machine Pistol
Skin Halloween Fog Machine Rifle
Skin Halloween Fog Machine Scepter
Skin Halloween Fog Machine Shield
Skin Halloween Fog Machine Spear
Skin Halloween Fog Machine Staff
Skin Halloween Fog Machine Sword
Skin Halloween Fog Machine Torch
Skin Halloween Fog Machine Warhorn
@7EkuN
MapCinematic Achievement Risen Cliff
@7HSMC
PvP Alpine Weapon Dagger Skin
PvP Alpine Weapon Greatsword Skin
PvP Alpine Weapon Shield Skin
PvP Alpine Weapon Staff Skin
PvP Alpine Weapon Sword Skin
PvP Alpine Weapon Trident Skin
PvP Regrown Weapon Dagger Skin
PvP Regrown Weapon Greatsword Skin
PvP Regrown Weapon Shield Skin
PvP Regrown Weapon Staff Skin
PvP Regrown Weapon Sword Skin
PvP Regrown Weapon Trident Skin
PvP Wetland Golem Loot Box
PvP Wetland Inquest Loot Box
@7HrJj
Mini Pet Celestial Rooster
Mini Pet Corrupted Trahearne
Mini Pet Red Spark
@7Ritt
Item Mini Ryland
Mini Ryland
@7Wy0b
Mad King Tower
@7eJK1
Branded Earth Elemental Intelligence
@7hJyI
Achievement Desert Highlands Mount Race
@7hMf/
Item MTX Cute Poses Emote Tome
@7iZFi
PvP Season 41
@7luwu
Brand
@7r+rf
Branded Ogre Intelligence
@7tDr8
Skin MTX Fishing Rod Jade Tech
@7v3mt
Leyline Source 	2	1-6
@7xGDB
Dye Abyssal Depths
Dye Abyssal Flame
Dye Abyssal Ridge
Dye Abyssal Rose
Dye Abyssal Sun
Dye Abyssal Twilight
@7xfKx
Cave Abyss 	2	1-4
High Winds 	2	1-14
@8/dEi
Largos Fountain 	2	1-6
@81Y57
Skin Skyforged Axe
Skin Skyforged Dagger
Skin Skyforged Focus
Skin Skyforged Greatsword
Skin Skyforged Hammer
Skin Skyforged Mace
Skin Skyforged Pistol
Skin Skyforged Rifle
Skin Skyforged Scepter
Skin Skyforged Shield
Skin Skyforged Staff
Skin Skyforged Sword
Skin Skyforged Torch
Skin Skyforged Warhorn
@822Py
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@86Gor
Banner
Burst
Burst Weapon
Consecration
Detonation
Dual Attack
Dual Wield
Elite Skills
Elixir
Engage
Glyph
Harpoon Gun
Heal Skills
Leap Combo
Meditation
Movement
Physical
Pistol
Placeholder
Preparation
Primal
Profession Mechanic
Rage
Shout
Signet
Stance
Trap
Warrior Skills
Weapon
Well
@8HGq0
Arrow Cart Blueprint
Ballista Blueprint
Catapult Blueprint
Flame Ram Blueprint
Shield Generator Blueprint
Trebuchet Blueprint
@8Hj3V
PvP Season 42
@8K4la
Mordrem Maggot Spit
Mordrem Maggot Tunnel
@8R+Ju
WvW Mists Arena Blue
WvW Mists Arena Green
WvW Mists Arena Red
@8R0aG
Outfit Casual Clothing
Outfit Casual Hoodie Clothing
Outfit Cherry Blossom Clothing
Outfit Common Clothing
Outfit Country Lace Clothing
Outfit Designer Hoodie Clothing
Outfit Fallen Balthazar
Outfit Khaki Clothing
Outfit Layered Vest Clothing
Outfit Leather Hoodie Clothing
Outfit Ornate Clothing
Outfit Riding Clothes
Outfit Silk Brocade
Outfit Starborn
Outfit Striped Silk Clothing
Outfit Sunspear
@8TU+m
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@8UbbI
Cave 01
@8YQOy
Chatter Army Player Asura Female
Chatter Army Player Asura Male
Chatter Army Player Human Female
Chatter Army Player Human Male
Chatter Army Player Norn Female
Chatter Army Player Norn Male
Chatter Army Player Sylvari Female
Chatter Army Player Sylvari Male
@8Z+ll
AsuraFemale
AsuraMale
CharrFemale
CharrMale
HumanFemale
HumanMale
NornFemale
NornMale
SylvariFemale
SylvariMale
@8ZMVM
MONSTER ONLY Ghost Bull Unarmed
@8bcBo
Branded Earth Elemental Intelligence
@8cdQv
AchievementCategory Bonus Event Extra Life
@8dIH0
Recipe Spirit Containment Unit
Recipe Spyglass
Trophy Chase Bria
Trophy Chase Cliffside
Trophy Chase Crevasse
Trophy Chase Grenth
Trophy Chase Heart
Trophy Chase Jade
Trophy Chase Labyrinth
Trophy Chase Lament
Trophy Chase Lodge
Trophy Chase Memorial
Trophy Chase Reactor
Trophy Chase Rest
Trophy Chase Rookery
Trophy Chase Ruins
Trophy Chase Seclusion
Trophy Chase Serenity
Trophy Chase Settlement
Trophy Chase Stones
Trophy Chase Tears
Trophy Chase Wall
Trophy Hidden Garden
Trophy Spirit Containment
Trophy Spirit Containment Unit
@8e3qW
Bloodstone
Jade Construct
@8jo9f
Location Camera 	2	1-5
@8otPL
PvP Season 07
@8q/Sy
Jubilee Weapon Axe
Jubilee Weapon Axe PvP
Jubilee Weapon Axe Skin
Jubilee Weapon Dagger
Jubilee Weapon Dagger PvP
Jubilee Weapon Dagger Skin
Jubilee Weapon Focus
Jubilee Weapon Focus PvP
Jubilee Weapon Focus Skin
Jubilee Weapon Greatsword
Jubilee Weapon Greatsword PvP
Jubilee Weapon Greatsword Skin
Jubilee Weapon Hammer
Jubilee Weapon Hammer PvP
Jubilee Weapon Hammer Skin
Jubilee Weapon Longbow
Jubilee Weapon Longbow PvP
Jubilee Weapon Longbow Skin
Jubilee Weapon Mace
Jubilee Weapon Mace PvP
Jubilee Weapon Mace Skin
Jubilee Weapon Pistol
Jubilee Weapon Pistol PvP
Jubilee Weapon Pistol Skin
Jubilee Weapon Rifle
Jubilee Weapon Rifle PvP
Jubilee Weapon Rifle Skin
Jubilee Weapon Scepter
Jubilee Weapon Scepter PvP
Jubilee Weapon Scepter Skin
Jubilee Weapon Shield
Jubilee Weapon Shield PvP
Jubilee Weapon Shield Skin
Jubilee Weapon Shortbow
Jubilee Weapon Shortbow PvP
Jubilee Weapon Shortbow Skin
Jubilee Weapon Staff
Jubilee Weapon Staff PvP
Jubilee Weapon Staff Skin
Jubilee Weapon Sword
Jubilee Weapon Sword PvP
Jubilee Weapon Sword Skin
Jubilee Weapon Torch
Jubilee Weapon Torch PvP
Jubilee Weapon Torch Skin
Jubilee Weapon Warhorn
Jubilee Weapon Warhorn PvP
Jubilee Weapon Warhorn Skin
Scarlet Shoulder Heavy
Scarlet Shoulder Light
Scarlet Shoulder Light PvP
Scarlet Shoulder Medium
@8tKNC
AudioDef
@8uOxW
RangedAttackTest_DW
@9+9R0
Item MTX Giant Shuriken Backpack
Item MTX Giant Shuriken Glider
Skin MTX Giant Shuriken Glider Backpack
@91xmo
Marker Mastery Vendor Itzel
@92suu
DELETE ME
@94gYt
Emote MTX Channel
@96D9r
Cave 	2	1-10
@9Cl9O
Sector Sky Tower Sky
@9D1f6
Wintersday Mortar Controller
@9DU2x
Cave 01
Cave 04
@9K4UN
Dye Exclusive Pineapple
Dye Exclusive Seraphim
Dye Exclusive Straw
Dye Exclusive Yellow Lion
@9RDm6
Dye Exclusive Celestial Blue
Dye Exclusive Cerulean
Dye Exclusive Cerulean Night
Dye Exclusive Dawn
Dye Exclusive Radiant Gold
Dye Radiant Brass
@9RPeN
Engineer Alchemy
Engineer Explosives
Engineer Firearms
Engineer Holosmith
Engineer Inventions
Engineer Mechanist
Engineer Scrapper
Engineer Tools
@9ReGL
Skin Scavenged Obsidian Axe
Skin Scavenged Obsidian Dagger
Skin Scavenged Obsidian Focus
Skin Scavenged Obsidian Greatsword
Skin Scavenged Obsidian Hammer
Skin Scavenged Obsidian Mace
Skin Scavenged Obsidian Pistol
Skin Scavenged Obsidian Rifle
Skin Scavenged Obsidian Scepter
Skin Scavenged Obsidian Shield
Skin Scavenged Obsidian Spear
Skin Scavenged Obsidian Staff
Skin Scavenged Obsidian Sword
Skin Scavenged Obsidian Torch
Skin Scavenged Obsidian Warhorn
@9TvQK
Achievement Four Winds Effigy Extinguisher
Achievement Four Winds Weekly
AchievementCategory Four Winds Crown Pavilion
AchievementCategory Four Winds Daily
AchievementCategory Four Winds Queen's Gauntlet
Progress Achievement Four Winds Weekly
@9YGqG
Harbinger Shroud
Punishment
@9ZUIB
MONSTER ONLY Molten Dredge Mace
MONSTER ONLY Molten Dredge Pick
MONSTER ONLY Molten Dredge Rifle
MONSTER ONLY Molten Dredge Shield
MONSTER ONLY Molten Dredge Staff
MONSTER ONLY Molten Dredge Sword
MONSTER ONLY Molten Flame Legion Axe
MONSTER ONLY Molten Flame Legion Bow
MONSTER ONLY Molten Flame Legion Dagger
MONSTER ONLY Molten Flame Legion Greatsword
MONSTER ONLY Molten Flame Legion Shield
MONSTER ONLY Molten Flame Legion Sword
@9dATk
Player Mount Affinity
Player Mount Team
@9gSHp
Mount Springer Mount NPC
@9jJSO
Bundle WvW Arrow Cart Controller
Bundle WvW Ballista Controller
Bundle WvW Cannon Controller
Bundle WvW Catapult Controller
Bundle WvW Flame Ram Controller
Bundle WvW Mortar Controller
Bundle WvW Shield Generator Controller
Bundle WvW Trebuchet Controller
Bundle WvW Turret Door Controller
@9klTA
Achievement WvW Infinite Arrow Cart
Achievement WvW Infinite Ballista
Achievement WvW Infinite Catapult
Achievement WvW Infinite Ram
Achievement WvW Infinite Shield Generator
Achievement WvW Infinite Siege Golem
Achievement WvW Infinite Trebuchet
@9q/Jw
Placeholder
@A+z8V
Elementalist
@A4n+i
Dye Exclusive Charred
Dye Exclusive Cinders
Dye Exclusive Deep Glacial Sky
Dye Exclusive Deep Glacial Teal
Dye Exclusive Flame
Dye Exclusive Flare
Dye Exclusive Glacial Sky
Dye Exclusive Glacial Teal
Dye Exclusive Molten
Dye Exclusive Pyre
Dye Exclusive Shiver Sea
Dye Exclusive Shiver Sky
@A8e3Q
Asura Female
Asura Male
Charr Female
Charr Male
Human Female
Human Male
Norn Female
Norn Male
Sylvari Female
Sylvari Male
@AF+AP
Desert Archipelago
@AI4lV
Achievement Helping Hylek Kill Krait
Progress Helping Hylek Kill Krait
@AJtzb
Dye Exclusive Blacklight
Dye Exclusive Cobolt
Dye Exclusive Cyanide
Dye Exclusive Limonite
Dye Exclusive Vincent
Dye Exclusive Violite
@AM3OG
Mini Pet Southsun Faren
Mini Pet Southsun Kasmeer
@ANskb
Imp Dark Summoned
Imp Fire Summoned
Imp Ice Summoned
@ARsmG
AchievementCategory Sunken Chest
AchievementCategory Sunken Chest Daily
@AVOvl
Bundle Shield Generator Blueprint Infinite
Shield Generator Blueprint Infinite
WvW Shield Generator Blueprint Bundle Infinite
@AWGzU
UNUSED
@AZ0mF
Mount Dismount
@AblHA
Jubilee Champion Axe
Jubilee Champion Hammer
Jubilee Champion Shield
Jubilee Champion Sword
@Accom
Skin Shattered Axe
Skin Shattered Dagger
Skin Shattered Focus
Skin Shattered Greatsword
Skin Shattered Hammer
Skin Shattered Mace
Skin Shattered Pistol
Skin Shattered Rifle
Skin Shattered Scepter
Skin Shattered Shield
Skin Shattered Staff
Skin Shattered Sword
Skin Shattered Torch
Skin Shattered Warhorn
@AcfL7
MapCinematic Achievement Alpine Hall
@AdCPQ
Fanged Iboga Intelligence
Lurk Fanged Iboga
Unlurk Fanged Iboga
@AgYqk
Peacemaker Scepter Blinding Flash
Peacemaker Scepter Lightning Whip
Peacemaker Scepter Static Field
Peacemaker Staff Fireball
Peacemaker Staff Flame Aura
Peacemaker Staff Flame Burst
@Agw4E
Adventures
@An+nE
Junk Fishing Broken Bottle
Junk Fishing Broken Hook
Junk Fishing Broken Oar
Junk Fishing Broken Rod
Junk Fishing Broken Trident
Junk Fishing Crumbled Statue
Junk Fishing Driftwood
Junk Fishing Fish Head
Junk Fishing Peg Leg
Junk Fishing Rusted Mechanism
Junk Fishing Tangled Net
@As6NO
DELETE ME
DELETE ME 2
DELETE ME 3
@Asf6v
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@Asy42
Bundle Event Valley Headland Boulder
Bundle Event Valley Headland Centaur Supplies
Bundle Event Valley Headland Crossbow Controller
Bundle Event Valley Headland Harpy Egg
Bundle Event Valley Headland Mortar Controller
@Au/Q2
Apothecary
Assassin
Astral
Avatar
Barbarian
Basilisk
Berserker
Carrion
Cavalier
Celestial
Cleric
Commander
Crusader
Demolisher
Destroyer
Dire
Diviner
Dragon
Grieving
Harrier
Heretic
Knight
Magi
Marauder
Marshal
Mender
Mercenary
Minstrel's
Nomad
Paladin
Rabid
Rampager
Sage
Seeker
Sentinel
Settler
Shaman
Sinister
Soldier
Stat DEPRECATED
Stat DEPRECATED 02
Stat DEPRECATED 03
Swashbuckler
Trailblazer's
Tyrant
Valkyrie
Vigilant
Viper's
Wanderer's
Wizard
@AxDd1
Cave 01
Cave 02
Cave Ice 01
@AzrEB
Additional Gold
@B0LGI
MapCinematic Achievement Valley Headland
@B1a5D
Level 11
Level 11 Elementalist
Level 11 Engineer
Level 11 Guardian
Level 11 Mesmer
Level 11 Necromancer
Level 11 Ranger
Level 11 Thief
Level 11 Warrior
Level 3 Elementalist
Level 3 Engineer
Level 3 Guardian
Level 3 Mesmer
Level 3 Necromancer
Level 3 Ranger
Level 3 Thief
Level 3 Warrior
Level 5 Elementalist
Level 5 Engineer
Level 5 Guardian
Level 5 Mesmer
Level 5 Necromancer
Level 5 Ranger
Level 5 Thief
Level 5 Warrior
Level 6
@B2IiD
GliderSkin MTX Glider Sylph Wings
Item MTX Glider Sylph Wings
@B3Jgj
Dye Exclusive Alpine
Dye Exclusive Blue Lion
Dye Exclusive Kyanite
Dye Exclusive Vista
@B545V
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@B5wdY
Cave 01
@B6Co/
Mists
Tyria
@B6Lgy
Item Mini Fire Tornado
Item Mini Valette Wi
Item Mini White Mantle Battle Mage
Mini Fire Tornado
Mini Valette Wi
Mini White Mantle Battle Mage
@B6XGP
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@BB7fA
Achievement Hint Completion
Achievement Master Axe
Achievement Master Dagger
Achievement Master Focus
Achievement Master Greatsword
Achievement Master Hammer
Achievement Master Harpoon
Achievement Master Longbow
Achievement Master Mace
Achievement Master Pistol
Achievement Master Rifle
Achievement Master Scepter
Achievement Master Shield
Achievement Master Shortbow
Achievement Master Speargun
Achievement Master Staff
Achievement Master Sword
Achievement Master Torch
Achievement Master Trident
Achievement Master Warhorn
Achievement Slayer Awakened
Achievement Slayer Bandit
Achievement Slayer Basilisk
Achievement Slayer Batwing
Achievement Slayer Centaur
Achievement Slayer Devourer
Achievement Slayer Djinn
Achievement Slayer Drake
Achievement Slayer Dredge
Achievement Slayer Elemental
Achievement Slayer Ettin
Achievement Slayer Fish
Achievement Slayer Flame Legion
Achievement Slayer Forged
Achievement Slayer Ghost
Achievement Slayer Giant
Achievement Slayer Grawl
Achievement Slayer Griffon
Achievement Slayer Harpy
Achievement Slayer Hylek
Achievement Slayer Imp
Achievement Slayer Inquest
Achievement Slayer Insect
Achievement Slayer Jotun
Achievement Slayer Krait
Achievement Slayer Minotaur
Achievement Slayer Nightmare Court
Achievement Slayer Ogre
Achievement Slayer Ooze
Achievement Slayer Pirate
Achievement Slayer Plant
Achievement Slayer Raptor
Achievement Slayer Skale
Achievement Slayer Skelk
Achievement Slayer Skritt
Achievement Slayer Spider
Achievement Slayer Troll
Achievement Slayer Undead Dragon
Achievement Slayer Wind Rider
@BBm/E
Guardian Firebrand
Guardian Honor
Guardian Knight
Guardian Radiance
Guardian Valor
Guardian Virtues
Guardian Willbender
Guardian Zeal
@BF4x4
PvP Season 11
@BJh1J
Recipe Warhorn Precursor T	1	1-3
Trophy Armadillo Pelt
Trophy Bull Pelt
Trophy Chicken Pelt
Trophy Crab Legs
Trophy Crow Feather
Trophy Deer Pelt
Trophy Frog Legs
Trophy Hawk Feather
Trophy Mosquito Wings
Trophy Osprey Feather
Trophy Pig Hide
Trophy Rabbit Pelt
Trophy Raccoon Pelt
Trophy Rat Tail
Trophy Raven Feather
Trophy Snowy Owl Feather
Trophy Sparkfly Wings
Trophy Spider Legs
Trophy Terebinth
Trophy Tropical Feather
Trophy Wolf Loyalty
Trophy Wolf Pheromones
@BOe8U
Recipe Illuminator
Trophy Aurora Glow
Trophy Blazeridge Defender
Trophy Branded Glow
Trophy Brisban Liberator
Trophy Caledon Liberator
Trophy Chaotic Light
Trophy Cleansing Light
Trophy Collapsed Skylight
Trophy Daysword Blade Requisition
Trophy Daysword Hilt Requisition
Trophy Demetra Illumination
Trophy Dwayna Light
Trophy Fawcett Sunbeam
Trophy Frosty Glow
Trophy Ghostly Light
Trophy Golden Orrian Light
Trophy Griffonrook Glow
Trophy Guiding Light
Trophy Hawke Liberator
Trophy Hidden Sunlight
Trophy Hinterlands Liberator
Trophy Homeland Reclaimer
Trophy Hylek Defender
Trophy Icy Light
Trophy Irradiated Light
Trophy Jeztar Glow
Trophy Kessex Liberator
Trophy Leylight
Trophy Loreclaw Light
Trophy Lornar Defender
Trophy Luminate Illumination
Trophy Misty Glow
Trophy Phosphorescent Glow
Trophy Sacrifice Savior
Trophy Settlement Supporter
Trophy Smoky Sunlight
Trophy Soft Glow
Trophy Stormlight
Trophy Sunbringer
Trophy Tropical Sunlight
Trophy Unguent Illumination
Trophy Watery Glow
Trophy Wealdwood Light
Trophy World Defender
Trophy Zephyrite Liberator
@BPAPr
Buff Bug 	2	1-8
@BQNn+
Title Birthday 	2	1-10
@BbpNm
Waypoint Unlock Box
Waypoint Unlock Cities
Waypoint Unlock Maguuma
@Bk8m3
Cave 01
@Bp5rI
Buff Guardian Firebrand Tome of Courage
Buff Guardian Firebrand Tome of Justice
Buff Guardian Firebrand Tome of Resolve
Guardian Firebrand Stow Tome
Tome of Courage
Tome of Justice
Tome of Justice 1 Searing Spell
Tome of Justice 2 Igniting Burst
Tome of Justice 3 Heated Rebuke
Tome of Justice 4 Scorched Aftermath
Tome of Resolve
Tome of Resolve 1 Desert Bloom
Tome of Resolve 2 Radiant Recovery
Tome of Resolve 3 Azure Sun
Tome of Resolve 4 Shining River
@Bpdeg
PvP Season 01
@BuloU
Race Asura
Race Charr
Race Human
Race Norn
Race Sylvari
@BwM7T
Hint Jackal Engage
Hint Jackal Movement
Hint Jackal Phasing
Hint Springer Movement
Hint Turtle Ammo
Hint Turtle Movement
Hint Turtle Multiplayer
@C+iW/
NavigationLinkDef 	2	2-91
NavigationNodeDef 	2	2-59
NavigationLinkDef
NavigationNodeDef
@C42dV
Material Ambrite
Material Ambrite Weapon Axe
Material Ambrite Weapon Dagger
Material Ambrite Weapon Focus
Material Ambrite Weapon Greatsword
Material Ambrite Weapon Hammer
Material Ambrite Weapon Longbow
Material Ambrite Weapon Mace
Material Ambrite Weapon Pistol
Material Ambrite Weapon Rifle
Material Ambrite Weapon Scepter
Material Ambrite Weapon Shield
Material Ambrite Weapon Short Bow
Material Ambrite Weapon Staff
Material Ambrite Weapon Sword
Material Ambrite Weapon Torch
Material Ambrite Weapon Warhorn
Material Thread Cotton
Material Thread Gossamer
Material Thread Jute
Material Thread Linen
Material Thread Silk
Material Thread Wool
Material Wood Dowel Elder
Material Wood Dowel Green
Material Wood Dowel Hard
Material Wood Dowel Seasoned
Material Wood Dowel Soft
@C7Yvo
Buff Stacking Shield
Buff Stacking Shield Tracker
Buff Taking Aim
Effect Stacking Shield
Effect Taking Aim
@C9w+S
Cave 	2	1-6
@CBs27
Ballista Blueprint Infinite
Bundle Ballista Blueprint Infinite
WvW Ballista Blueprint Bundle Infinite
@CG0Tb
Aetherblade Hideout Quick
Boneskinner Quick
Cosmic Observatory Quick
Kaineng Overlook Quick
Old Lion Court Quick
Temple of Febe Quick
Whisper of Jormag Quick
Xunlai Jade Junkyard Quick
@CHRlm
Mordrem Vinetooth Feast
@CJ1R1
Skill Abyss Well
Skill Corrosive Blast
Skill Dark Orb
Skill Ring of Despair
Skill Wrath of the Abyss
@CKBjZ
Mesmer Rifle 	1	1-5
@CLde8
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@CN0Ui
Trophy Arctic Jellyfish Stinger
Trophy Armored Fish Tooth
Trophy Barracuda Tooth
Trophy Breekeelee Bracelet
Trophy Brooloonu Bracelet
Trophy Droknah Bracelet
Trophy Electric Fish Tooth
Trophy Giant Jellyfish Stinger
Trophy Kahloipoi Bracelet
Trophy Koolookuu Bracelet
Trophy Lashoosh Bracelet
Trophy Moogooloo Bracelet
Trophy Moshpoipoi Bracelet
Trophy Okarinoo Bracelet
Trophy Oogooth Bracelet
Trophy Orsippus Bracelet
Trophy Soggorsort Bracelet
Trophy Spiketail Spike
Trophy Twoloop Bracelet
Trophy Urgulp Bracelet
Trophy Vonooroovah Bracelet
@CTwdA
Dye Exclusive Amenity
Dye Exclusive Fling
Dye Exclusive Onset
Dye Exclusive Perseverance
Dye Exclusive Prosperity
Dye Exclusive Recall
@CU8Ye
Bundle Engineer Elite Mortar Kit
Bundle Engineer Utility Bomb Kit
Bundle Engineer Utility Elixir Gun
Bundle Engineer Utility Flamethrower
Bundle Engineer Utility Grenade Kit
Bundle Engineer Utility Med Kit
@CUixo
Hint Mastery Panel
Hint Mastery Tutorial 1
Hint Mastery Tutorial 2
@CZwjV
Sand Eel Bite
@CbdoR
Transform Desert Harpy
Transform Iboga
Transform Jacaranda
Transform Sand Eel
Transform Sand Lion
Transform Sand Lioness
Transform Sand Shark
Transform Scarab
@CibJn
Desert Moon
@Cj+kl
AudioDef
@Ck1C2
Cave Ice 	2	1-3
Cave Machine 	2	1-3
Cave 01
@Ckjpw
AchievementCategory Sky Dream
AchievementCategory Sky Rise
AchievementCategory Sky Spire
AchievementCategory Sky Tower
@ClBnO
Cinematic Orrian 	1	1-3
Cinematic Jotun Axe
Cinematic Jotun Bow
@Cmf8W
Occam's Revolver
@Cmu/Z
Engineer Blast Gyro
Engineer Bulwark Gyro
Engineer Shredder Gyro
Engineer Utility Blast Gyro
Engineer Utility Bulwark Gyro
Engineer Utility Purge Gyro
Engineer Utility Shredder Gyro
@CnD8j
Marker Nuhoch Wallow to Abyssal Colonnade
Marker Nuhoch Wallow to Acan's Hermitage
Marker Nuhoch Wallow to Alchemist's Ledge
Marker Nuhoch Wallow to Beetle Fields
@CoGlo
Skin Order Whispers Heavy Boots
Skin Order Whispers Heavy Coat
Skin Order Whispers Heavy Gloves
Skin Order Whispers Heavy Helm
Skin Order Whispers Heavy Leggings
Skin Order Whispers Heavy Shoulders
Skin Order Whispers Light Boots
Skin Order Whispers Light Coat
Skin Order Whispers Light Gloves
Skin Order Whispers Light Helm
Skin Order Whispers Light Leggings
Skin Order Whispers Medium Boots
Skin Order Whispers Medium Coat
Skin Order Whispers Medium Gloves
Skin Order Whispers Medium Helm
Skin Order Whispers Medium Leggings
Skin Order Whispers Medium Shoulders
@CodQA
Cave 	2	1-3
Cave Water 	2	1-3
@CvHag
QA Determine Self
QA Health Beam
QA Tractor Beam
@D/3Rz
NavigationLinkDef 	2	2-584
NavigationNodeDef 	2	2-94,96-104,106-203,209,211,213-268,270-272,274-293,296-301,304-317,319-330,332-369,371-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@D5fjU
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@D7foc
Effect Glider Scaled Dragon Charr
Effect Glider Scaled Dragon Norn
Effect Glider Spectral
Effect MTX Glider Black Feather Wings
Effect MTX Glider Crystal Arbiter
Effect MTX Glider Cube Matrix
Effect MTX Glider Floral
Effect MTX Glider Ironclad
Effect MTX Glider Phoenix
Effect MTX Glider Timekeeper
Effect MTX Glider Timekeeper Charr
Effect MTX Glider White Feather Wings
Effect MTX Glider White Mantle
Glider Beastslayer
Glider Beastslayer Charr
Glider Bloodstone
Glider Bubble
Glider Classical
Glider Glacial
Glider Glacial Asura
Glider Glacial Charr
Glider Glacial Norn
Glider Grasping Phantom
Glider Moth Wings
Glider Mursaat Wings
Glider Phoenix Kite
Glider Scaled Dragon
Glider Scaled Dragon Charr
Glider Scaled Dragon Norn
Glider Shattered Cathedral
Glider Soul River
Glider Sunspear
Glider Sunspear Charr
Glider Sunspear Norn
Glider Ugly Wool
Item MTX Glider Legion Jetpack
@D8biy
Command
Spirit
Survival
@D9m+X
Camera 	2	1-3
Location Camera 	2	1-3
Location Camera Target 	2	1-3
@DADty
Branded Devourer Intelligence
@DDfyD
Assassin Transform Weapon
@DG15r
Skin Skyscale Axe
Skin Skyscale Dagger
Skin Skyscale Focus
Skin Skyscale Greatsword
Skin Skyscale Hammer
Skin Skyscale Mace
Skin Skyscale Pistol
Skin Skyscale Rifle
Skin Skyscale Scepter
Skin Skyscale Shield
Skin Skyscale Staff
Skin Skyscale Sword
Skin Skyscale Torch
Skin Skyscale Warhorn
@DGnVE
Lurk Sand Shark
Sand Shark Intelligence
Unlurk Sand Shark
Unlurk Sand Shark Breach
@DHhln
Dye Carnage Orange
Dye Crushed Bone
Dye Eerie Purple
Dye Ember Red
Dye Harrowing Maroon
Dye Ominous Yellow
@DJcpv
Revenant
@DQaIu
Cave 01
Cave 02
@DR9fI
Unused 	2	0-3
@DRhh3
C3 Q1 Human
C3 Q3 Human
C3 Q5 Human
C3 Q7 Human
C3 Q9 Human
@DRvwD
Skin MTX Fishing Rod Geomantic
@DUW5V
Effect Fishing Line
Effect Fishing Line Spiritwood
@Dbukz
Skin Envoy Legendary Heavy Boots
Skin Envoy Legendary Heavy Coat
Skin Envoy Legendary Heavy Gloves
Skin Envoy Legendary Heavy Helm
Skin Envoy Legendary Heavy Legs
Skin Envoy Legendary Heavy Shoulders
Skin Envoy Legendary Light Boots
Skin Envoy Legendary Light Coat
Skin Envoy Legendary Light Gloves
Skin Envoy Legendary Light Helm
Skin Envoy Legendary Light Legs
Skin Envoy Legendary Light Shoulders
Skin Envoy Legendary Medium Boots
Skin Envoy Legendary Medium Coat
Skin Envoy Legendary Medium Gloves
Skin Envoy Legendary Medium Helm
Skin Envoy Legendary Medium Legs
Skin Envoy Legendary Medium Shoulders
@DgHVl
Buff Pavilion Asura
Buff Pavilion Charr
Buff Pavilion Human
Buff Pavilion Norn
Buff Pavilion Sylvari
@DjGzm
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@DmNnx
Transform Regrown Hawke Organ
@DmQ9E
GliderSkin MTX Glider Venombite Wings
Item MTX Glider Venombite Wings
@DoXoj
AchievementCategory PvP Silent Storm
@DonJk
Water Djinn Ice Storm
@DqrCQ
UNUSED
@Duyvv
Sand Shark Breach
@DyLlt
Item MTX Fishing Rod Mad King
Item MTX Fishing Rod Midnight Lotus
Item MTX Fishing Rod Red Crane
@DyRS6
Recipe Staff Precursor T	1	1-3
Recipe Canvas
Recipe Paint Blue
Recipe Paint Green
Recipe Paint Orange
Recipe Paint Purple
Recipe Paint Red
Recipe Paint Yellow
Trophy Canvas
Trophy Experiencing Crystal
Trophy Jotun Star
Trophy Light Chak
Trophy Paint Blue
Trophy Paint Green
Trophy Paint Orange
Trophy Paint Purple
Trophy Paint Red
Trophy Paint Yellow
@E/flp
Sector Sky Tower Sky
@E8FCf
Mount Skyscale Mount NPC
@E9tqT
Dungeon Garden Nightmare Scepter
Dungeon Garden Nightmare Staff
Dungeon Garden Plant Wolf
@ECp4t
WvW Alpine Weapon Axe
WvW Alpine Weapon Dagger
WvW Alpine Weapon Focus
WvW Alpine Weapon Greatsword
WvW Alpine Weapon Hammer
WvW Alpine Weapon Harpoon
WvW Alpine Weapon Longbow
WvW Alpine Weapon Mace
WvW Alpine Weapon Pistol
WvW Alpine Weapon Rifle
WvW Alpine Weapon Scepter
WvW Alpine Weapon Shield
WvW Alpine Weapon Shortbow
WvW Alpine Weapon Speargun
WvW Alpine Weapon Staff
WvW Alpine Weapon Sword
WvW Alpine Weapon Torch
WvW Alpine Weapon Trident
WvW Alpine Weapon Warhorn
WvW Asuran Weapon Axe
WvW Asuran Weapon Dagger
WvW Asuran Weapon Focus
WvW Asuran Weapon Greatsword
WvW Asuran Weapon Hammer
WvW Asuran Weapon Harpoon
WvW Asuran Weapon Longbow
WvW Asuran Weapon Mace
WvW Asuran Weapon Pistol
WvW Asuran Weapon Rifle
WvW Asuran Weapon Scepter
WvW Asuran Weapon Shield
WvW Asuran Weapon Shortbow
WvW Asuran Weapon Speargun
WvW Asuran Weapon Staff
WvW Asuran Weapon Sword
WvW Asuran Weapon Torch
WvW Asuran Weapon Trident
WvW Asuran Weapon Warhorn
WvW Valley Weapon Axe
WvW Valley Weapon Dagger
WvW Valley Weapon Focus
WvW Valley Weapon Greatsword
WvW Valley Weapon Hammer
WvW Valley Weapon Harpoon
WvW Valley Weapon Longbow
WvW Valley Weapon Mace
WvW Valley Weapon Pistol
WvW Valley Weapon Rifle
WvW Valley Weapon Scepter
WvW Valley Weapon Shield
WvW Valley Weapon Shortbow
WvW Valley Weapon Speargun
WvW Valley Weapon Staff
WvW Valley Weapon Sword
WvW Valley Weapon Torch
WvW Valley Weapon Trident
WvW Valley Weapon Warhorn
@EDzqr
Effect MTX Glider Watchwork
Effect MTX Glider Watchwork Asura
GliderSkin MTX Glider Watchwork
@EEslZ
Skin Shining Ward Axe
Skin Shining Ward Dagger
Skin Shining Ward Focus
Skin Shining Ward Greatsword
Skin Shining Ward Hammer
Skin Shining Ward Mace
Skin Shining Ward Pistol
Skin Shining Ward Rifle
Skin Shining Ward Scepter
Skin Shining Ward Shield
Skin Shining Ward Spear
Skin Shining Ward Staff
Skin Shining Ward Sword
Skin Shining Ward Torch
Skin Shining Ward Warhorn
@EI4+2
Trophy Coagulated Ectoplasm
Trophy Spirit Weave
@ELOHQ
Agony
@EMyrR
Lurk Jungle Tendril
Unlurk Jungle Tendril
@ENjBD
WvW Human Weapon Axe
WvW Human Weapon Dagger
WvW Human Weapon Focus
WvW Human Weapon Greatsword
WvW Human Weapon Hammer
WvW Human Weapon Harpoon
WvW Human Weapon Longbow
WvW Human Weapon Mace
WvW Human Weapon Pistol
WvW Human Weapon Rifle
WvW Human Weapon Scepter
WvW Human Weapon Shield
WvW Human Weapon Shortbow
WvW Human Weapon Speargun
WvW Human Weapon Staff
WvW Human Weapon Sword
WvW Human Weapon Torch
WvW Human Weapon Trident
WvW Human Weapon Warhorn
WvW Norn Weapon Axe
WvW Norn Weapon Dagger
WvW Norn Weapon Focus
WvW Norn Weapon Greatsword
WvW Norn Weapon Hammer
WvW Norn Weapon Harpoon
WvW Norn Weapon Longbow
WvW Norn Weapon Mace
WvW Norn Weapon Pistol
WvW Norn Weapon Rifle
WvW Norn Weapon Scepter
WvW Norn Weapon Shield
WvW Norn Weapon Shortbow
WvW Norn Weapon Speargun
WvW Norn Weapon Staff
WvW Norn Weapon Sword
WvW Norn Weapon Torch
WvW Norn Weapon Trident
WvW Norn Weapon Warhorn
WvW Regrown Weapon Axe
WvW Regrown Weapon Dagger
WvW Regrown Weapon Focus
WvW Regrown Weapon Greatsword
WvW Regrown Weapon Hammer
WvW Regrown Weapon Harpoon
WvW Regrown Weapon Longbow
WvW Regrown Weapon Mace
WvW Regrown Weapon Pistol
WvW Regrown Weapon Rifle
WvW Regrown Weapon Scepter
WvW Regrown Weapon Shield
WvW Regrown Weapon Shortbow
WvW Regrown Weapon Speargun
WvW Regrown Weapon Staff
WvW Regrown Weapon Sword
WvW Regrown Weapon Torch
WvW Regrown Weapon Trident
WvW Regrown Weapon Warhorn
WvW Sylvari Weapon Axe
WvW Sylvari Weapon Dagger
WvW Sylvari Weapon Focus
WvW Sylvari Weapon Greatsword
WvW Sylvari Weapon Hammer
WvW Sylvari Weapon Harpoon
WvW Sylvari Weapon Longbow
WvW Sylvari Weapon Mace
WvW Sylvari Weapon Pistol
WvW Sylvari Weapon Rifle
WvW Sylvari Weapon Scepter
WvW Sylvari Weapon Shield
WvW Sylvari Weapon Shortbow
WvW Sylvari Weapon Speargun
WvW Sylvari Weapon Staff
WvW Sylvari Weapon Sword
WvW Sylvari Weapon Torch
WvW Sylvari Weapon Trident
WvW Sylvari Weapon Warhorn
@EQjpD
Void Pit 	2	1-6
@EQkhq
Elementalist Air
Elementalist Arcane
Elementalist Earth
Elementalist Fire
Elementalist Tempest
Elementalist Water
Elementalist Weaver
@ETPjl
Dye Exclusive Enameled Amenity
Dye Exclusive Enameled Anamnesis
Dye Exclusive Enameled Banana
Dye Exclusive Enameled Brass
Dye Exclusive Enameled Crimson
Dye Exclusive Enameled Emblaze
Dye Exclusive Enameled Generation
Dye Exclusive Enameled Jungle
Dye Exclusive Enameled Legacy
Dye Exclusive Enameled Longevity
Dye Exclusive Enameled Morning Glory
Dye Exclusive Enameled Onset
Dye Exclusive Enameled Perseverance
Dye Exclusive Enameled Reign
Dye Exclusive Enameled Sacrifice
Dye Exclusive Enameled Sky
Dye Exclusive Enameled Solitude
Dye Exclusive Enameled Strawberry
@EW2q8
Skin MTX Fishing Rod Shrine Guardian
@EWWNO
Achievement Desert Funerary Boots
Achievement Desert Funerary Coat
Achievement Desert Funerary Gloves
Achievement Desert Funerary Helm
Achievement Desert Funerary Leggings
Achievement Desert Funerary Shoulder
@EbYXu
Skill Profession 	1	1-7
Skill Utility 	1	1-3
Skill Weapon 	1	1-5
Move Dodge
Move Forward
Skill Weapon Swap
@EcHzZ
Event Bayou Golem
@Eeu+l
Unused Species 	2	2-4,6-10
@Ei2eV
Ambient
Animal
Asura
Bandit
Basilisk
Batwing
Bear
Bird
Boar
Cat
Centaur
Charr
Charr Renegade
Clockwork Nightmare
Crustacean
Crystal Dragon
Devourer
Dog
Dog Plant
Dog Warg
Drake
Dredge
Dwarf
Elemental
Ettin
Fire Dragon
Fish
Flame Legion
Fleshreaver
Giant
Golem
Grawl
Griffon
Guard
Hallucination
Harpy
Human
Ice Dragon
Imp
Inquest
Insect
Jotun
Jungle Dragon
Kodan
Krait
Largos
Machine
Mini Pet
Minotaur
Nightmare Court
Nightmare Court Duelist
Nightmare Court Pet
None
Norn
Ogre
Ogre Pet
Ooze
PVP Blue
PVP Green
PVP Player
PVP Red
Pirate
Pirate Pet
Plant
Player
Quaggan
Raptor
Reptile
Rodent
Ruminant
Skale
Skelk
Skritt
Sons of Svanir
Spider
Steam
Sylvari
Tengu
Test Dummy
Troll
Undead Dragon
Underworld
Windrider
Worm
Wyvern
@EjWJu
Container Birthday 	2	1-20
@EvRTI
Progress Achievement Desert Oasis Mount Race
@EyCA7
MapCinematic Achievement Valley Arch
@F+6vt
Dragon Ball
@F+jB0
Progress Dhuum's Butcher
@F/Thn
Ghostbore Controller
Quest Charr Tank
@F0esN
Title Volunteer
@F1nKM
Buff Gliding
@F1xNz
Choya Blue Needle Explosion
Choya Green Needle Explosion
Choya Red Needle Explosion
@F3eMG
Recipe Gloominator
Trophy Aetherblade
Trophy Aquatic Murk
Trophy Ascalon
Trophy Breach Copper Gloom
Trophy Breach Iron Gloom
Trophy Breach Platinum Gloom
Trophy Breach Silver Gloom
Trophy Captive Darkness
Trophy Cavernous Gloom
Trophy Cereboth Darkness
Trophy Coil Gloom
Trophy Crypt Gloom
Trophy Depths
Trophy Forsaken Gloom
Trophy Frozen Darkness
Trophy Grenth Darkness
Trophy Inky Blackness
Trophy Itlaocol Gloom
Trophy Jade Night
Trophy Malchor
Trophy Marionette
Trophy Meltdown
Trophy Mine Darkness
Trophy Modniir
Trophy Molten
Trophy Nightmare
Trophy Nightsword Blade Requisition
Trophy Nightsword Hilt Requisition
Trophy Obsidian Darkness
Trophy Ocean
Trophy Overlord
Trophy Pirates Darkness
Trophy Research
Trophy Rhendak Murk
Trophy Scarlet
Trophy Sorrow
Trophy Spelunker Dim
Trophy Swampy Gloom
Trophy Tangled Darkness
Trophy Tequatl Gloom
Trophy Tribulation Gloom
Trophy Underground Darkness
Trophy Underworld Murk
@F5gMa
DELETE ME 4
@FBN8U
PvP Arrow Cart Controller
PvP Flame Ram Controller
PvP Kyhlo Trebuchet Controller
PvP Mortar Controller
PvP Trebuchet Controller
@FEFVJ
Hair Deep Gray
Hair Icy Wine
Hair Midnight Teal
Hair Peacock
Hair Sea Breeze
@FEsLM
Dredge
Grawl
@FGr0C
Waterfall Large Mist 	2	1-5,8-9
Waterfall Medium 	1	21-23
Waterfall Medium Mist 	2	1-2,5,7
Waterfall Thin 	2	1-3
Waterfall Thin Mist 	2	1-5
Waterfall Wall 	2	1-9
Waterfall Large 05
@FIVZc
Mini Pet Exalted Caster
Mini Pet Monkey King
Mini Pet Mordrem Husk
Mini Pet Mordrem Troll
Mini Pet Spirit Tiger
@FLSrt
Sand Lioness Intelligence
@FNy6x
Summoned Jungle Tendril Hatchling
@FRSm3
Dye Abyssal Forest
Dye Arid
Dye Auric
Dye Bloom
Dye Jungle
Dye Nightmare
@FTJ8I
God Of The Mists 	2	1-4
@FYZl1
Bundle Event General Torch
@FjQ5g
PvP Season 26
@Fk6HX
Mini Pet Wintersday Angry Snowball 	2	1-3
Mini Pet Wintersday Snowball 	2	1-3
Mini Pet Lunar Choya
Mini Pet Lunar Dog
Mini Pet Lunar Horse
Mini Pet Lunar Luck Essence
Mini Pet Lunar Rat
Mini Pet Wintersday Angry Snowman
Mini Pet Wintersday Choya
Mini Pet Wintersday Freezie
Mini Pet Wintersday Freezie Heart
Mini Pet Wintersday Skritta Claws
Mini Pet Wintersday Tixx
Mini Pet Wintersday Toxx
@FkkvT
MapCinematic Achievement Regrown Brand
@FneaN
Duo Lab 	2	1-12,15-19
Repro 	1	1-5
Test Map - Artist 	1	1-9
Test Map - Designer 	1	1-8
Test Map - Programmer 	1	1-4
Test Map - Programmer - PROFPWNER 	1	1-5
Test Map - QA 	1	1-7,10-12,15,17,83,88,101
Test Map - Tools 	1	1-6
Test Map - Writer 	1	1-2,4-7
Designer Templates
Duo Demo Map
Gadgets Test
Performance Benchmark
QA Event Testing
Scenario
Species Test
Test Map - Cinematic 1
Test Map - Composite
Test Map - Crash
Test Map - Creature - Review Instance
Test Map - Creature - Review Public
Test Map - Designer - Ben Miller
Test Map - Designer - Epic
Test Map - PR 1
Test Map - PR 2
Test Map - Programmer - Alex Yatskov
Test Map - Programmer - Austin Spafford
Test Map - Programmer - Francis
Test Map - Programmer - Habib Loew
Test Map - QA 02
Test Map - QA Aaron
Test Map - QA BVT
Test Map - QA Duo Tests
Test Map - QA Everett
Test Map - QA Hugh N
Test Map - QA Large
Test Map - QA Repro
Test Map - QA Repro 2
Test Map - QA Sound Testing
Test Map - Writer Dojo
@FuVO7
WvW Bear Trap
WvW Gravity Well
WvW Siege Shield
@Fx9k0
Mini Pet Axemaster Hareth
Mini Pet Charr Car
Mini Pet Forgal
Mini Pet Mai Trin
Mini Pet Marjory
Mini Pet Pocket Raptor
Mini Pet Sieran
Mini Pet Stonehead
Mini Pet Trahearne
Mini Pet Vinetooth Faolain
@FxlrX
Hair Celestial
Hair Chili Red
Hair Chocolate
Hair Copper
Hair Flame
Hair Night Shade
Hair Truffle
Hair White Smoke
@G+OMp
GliderSkin MTX Glider Elemental Fury
Item MTX Glider Elemental Fury
@G0wCY
Bundle Dwarven Powder Keg
Bundle Event Alpine Big Tasty Fish
Bundle Event Alpine Boulder
Bundle Event Alpine Captured Skritt
Bundle Event Alpine Dolyak Treat
Bundle Event Alpine Dolyak Treat Bag
Bundle Event Alpine Dredge Helmet
Bundle Event Alpine Dredge Molachev Cocktail
Bundle Event Alpine Dredge Ore Refined
Bundle Event Alpine Dredge Ore Unrefined
Bundle Event Alpine Dredge Sniper Rifle
Bundle Event Alpine Dredge Tank Blueprints
Bundle Event Alpine Durmand Priory Tablet
Bundle Event Alpine Dwarven Artifact
Bundle Event Alpine Jotun Axe
Bundle Event Alpine Jotun Shield
Bundle Event Alpine Jotun Sword
Bundle Event Alpine Lily Flower
Bundle Event Alpine Pungent Gladiolus Flower
Bundle Event Alpine Rabbit Held
Bundle Event Alpine Seraph Care Package
Bundle Event Alpine Smoke Bomb
Bundle Event Alpine Speckled Frost Mushroom
Bundle Event Alpine Stalagmite
@G1Xlp
Skin Full Moon Axe
Skin Full Moon Dagger
Skin Full Moon Focus
Skin Full Moon Greatsword
Skin Full Moon Hammer
Skin Full Moon Mace
Skin Full Moon Pistol
Skin Full Moon Rifle
Skin Full Moon Scepter
Skin Full Moon Shield
Skin Full Moon Spear
Skin Full Moon Staff
Skin Full Moon Sword
Skin Full Moon Torch
Skin Full Moon Warhorn
@G3vqj
Bundle WvW Puzzle Rock
Bundle WvW Puzzle Torch
@G58pQ
NavigationLinkDef 	2	2-22,24-32,34-279
NavigationNodeDef 	2	2-19,21-29,31-219
NavigationLinkDef
NavigationNodeDef
@GCRUH
NavigationLinkDef 	2	2-355,359,367,369,372-397,399-424,427-432,434-446,448-449,451-543,545-571,573,578-582,584-597
NavigationNodeDef 	2	2-223,227-247,249-253,255-268,270-272,274-293,296-301,305-317,319-330,332-369,371-383,387,391-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@GEtDV
Bundle WvW Bear Trap
Bundle WvW Gravity Well
Bundle WvW Siege Shield
@GFVAy
Dye Exclusive Embalm
Dye Exclusive Sarcophagus
Dye Exclusive Scourge
Dye Exclusive Tar
Dye Exclusive Urn
Dye Exclusive Vabbian Bronze
@GLnRe
Hint Personal Story 	1	2-8
Hint Bank
Hint Crafting
Hint Downed Penalty
Hint Feasts
Hint Gathering
Hint Jumping Puzzles
Hint Personal Story
Hint Salvaging
Hint Traits
Hint Wardrobe
Hint Wardrobe 1
Hint World Bosses
@GN5Rd
Ranger Pet Beetle Sprayer
Ranger Pet Bristleback Bristleback
Ranger Pet Smokescale Smokescale
Ranger Pet Wyvern Electric
Ranger Pet Wyvern Fire
@GRPRs
Skin Amber Weapon Axe
Skin Amber Weapon Dagger
Skin Amber Weapon Focus
Skin Amber Weapon Greatsword
Skin Amber Weapon Hammer
Skin Amber Weapon Longbow
Skin Amber Weapon Mace
Skin Amber Weapon Pistol
Skin Amber Weapon Rifle
Skin Amber Weapon Scepter
Skin Amber Weapon Shield
Skin Amber Weapon Shortbow
Skin Amber Weapon Staff
Skin Amber Weapon Sword
Skin Amber Weapon Torch
Skin Amber Weapon Warhorn
Skin Chak Axe
Skin Chak Dagger
Skin Chak Focus
Skin Chak Greatsword
Skin Chak Hammer
Skin Chak Mace
Skin Chak Pistol
Skin Chak Rifle
Skin Chak Scepter
Skin Chak Shield
Skin Chak Staff
Skin Chak Sword
Skin Chak Torch
Skin Chak Warhorn
Skin Jubilee Weapon Axe
Skin Jubilee Weapon Dagger
Skin Jubilee Weapon Focus
Skin Jubilee Weapon Greatsword
Skin Jubilee Weapon Hammer
Skin Jubilee Weapon Longbow
Skin Jubilee Weapon Mace
Skin Jubilee Weapon Pistol
Skin Jubilee Weapon Rifle
Skin Jubilee Weapon Scepter
Skin Jubilee Weapon Shield
Skin Jubilee Weapon Shortbow
Skin Jubilee Weapon Staff
Skin Jubilee Weapon Sword
Skin Jubilee Weapon Torch
Skin Jubilee Weapon Warhorn
Skin Machined Axe
Skin Machined Dagger
Skin Machined Focus
Skin Machined Greatsword
Skin Machined Hammer
Skin Machined Mace
Skin Machined Pistol
Skin Machined Rifle
Skin Machined Scepter
Skin Machined Shield
Skin Machined Staff
Skin Machined Sword
Skin Machined Torch
Skin Machined Warhorn
Skin Plated Axe
Skin Plated Dagger
Skin Plated Focus
Skin Plated Greatsword
Skin Plated Hammer
Skin Plated Mace
Skin Plated Pistol
Skin Plated Rifle
Skin Plated Scepter
Skin Plated Shield
Skin Plated Staff
Skin Plated Sword
Skin Plated Torch
Skin Plated Warhorn
Skin SAB Weapon Axe
Skin SAB Weapon Dagger
Skin SAB Weapon Focus
Skin SAB Weapon Greatsword
Skin SAB Weapon Hammer
Skin SAB Weapon Long Bow
Skin SAB Weapon Mace
Skin SAB Weapon Pistol
Skin SAB Weapon Rifle
Skin SAB Weapon Scepter
Skin SAB Weapon Shield
Skin SAB Weapon Short Bow
Skin SAB Weapon Staff
Skin SAB Weapon Sword
Skin SAB Weapon Torch
Skin SAB Weapon Warhorn
@GUtAa
Mini Pet Reef Rider
@GgZDk
Dimensional Anchor
@Gj2mU
Mini Pet Southsun Faren
Mini Pet Southsun Kasmeer
Transmutation Splitter
@GnN3r
Present Spawn Asura
Present Spawn Charr
Present Spawn Human
Present Spawn Norn
Present Spawn Sylvari
@GsPiO
Fractals Cosmic
Fractals Dredge
Fractals Grawl
Fractals Hub
Fractals Molten
Fractals Sky
Fractals Snow
Fractals Underwater
@Gsj0Z
Achievement PvP Capricorn Assaulter
Achievement PvP Capricorn Defender
Achievement PvP Coliseum Assaulter
Achievement PvP Coliseum Defender
Achievement PvP Djinn's Dominion Assaulter
Achievement PvP Djinn's Dominion Defender
Achievement PvP Foefire Assaulter
Achievement PvP Foefire Defender
Achievement PvP Kyhlo Assaulter
Achievement PvP Kyhlo Defender
Achievement PvP Niflhel Assaulter
Achievement PvP Niflhel Defender
Achievement PvP Silent Storm Assaulter
Achievement PvP Silent Storm Defender
Achievement PvP Skyhammer Assaulter
Achievement PvP Skyhammer Defender
Achievement PvP Spirit Watch Assaulter
Achievement PvP Spirit Watch Defender
Achievement PvP True Dragon
@Gu59R
Skin Exotic Kanaxai Axe
Skin Exotic Kanaxai Dagger
Skin Exotic Kanaxai Staff
Skin Exotic Kanaxai Sword
@GxCcQ
MONSTER ONLY Bandit Bomb
MONSTER ONLY Bandit Bow
MONSTER ONLY Bandit Dagger
MONSTER ONLY Bandit Hammer
MONSTER ONLY Bandit Mace
MONSTER ONLY Bandit Pistol
MONSTER ONLY Bandit Poisoner Speargun
MONSTER ONLY Bandit Rifle
MONSTER ONLY Bandit Rifleman Speargun
MONSTER ONLY Bandit Saboteur Unarmed
MONSTER ONLY Bandit Scout Speargun
MONSTER ONLY Bandit Shield
MONSTER ONLY Bandit Sword
MONSTER ONLY Bandit Torch
MONSTER ONLY Centaur Bow
MONSTER ONLY Centaur Catapult
MONSTER ONLY Centaur Polearm
MONSTER ONLY Centaur Staff
MONSTER ONLY Centaur Sword
MONSTER ONLY Centaur Unarmed
MONSTER ONLY Centaur War Beast Unarmed
MONSTER ONLY Charr Renegade Axe
MONSTER ONLY Charr Renegade Dagger
MONSTER ONLY Charr Renegade Rifle
MONSTER ONLY Charr Renegade Sword
MONSTER ONLY Dredge Mace
MONSTER ONLY Dredge Pick
MONSTER ONLY Dredge Rifle
MONSTER ONLY Dredge Shield
MONSTER ONLY Dredge Staff
MONSTER ONLY Dredge Suit Unarmed
MONSTER ONLY Dredge Sword
MONSTER ONLY Dredge Unarmed
MONSTER ONLY Ettin Mace
MONSTER ONLY Flame Legion Axe
MONSTER ONLY Flame Legion Bow
MONSTER ONLY Flame Legion Dagger
MONSTER ONLY Flame Legion Effigy
MONSTER ONLY Flame Legion Flamethrower
MONSTER ONLY Flame Legion Greatsword
MONSTER ONLY Flame Legion Shield
MONSTER ONLY Flame Legion Sword
MONSTER ONLY Ghost Axe
MONSTER ONLY Ghost Bow
MONSTER ONLY Ghost Dagger
MONSTER ONLY Ghost Focus
MONSTER ONLY Ghost Greatsword
MONSTER ONLY Ghost Hammer
MONSTER ONLY Ghost Mace
MONSTER ONLY Ghost Scepter
MONSTER ONLY Ghost Shield
MONSTER ONLY Ghost Staff
MONSTER ONLY Ghost Sword
MONSTER ONLY Golem Hazmat
MONSTER ONLY Golem Hazmat Unarmed
MONSTER ONLY Golem Unarmed
MONSTER ONLY Golem Unarmed Ranged
MONSTER ONLY Grawl Axe
MONSTER ONLY Grawl Bow
MONSTER ONLY Grawl Club
MONSTER ONLY Grawl Shield
MONSTER ONLY Grawl Staff
MONSTER ONLY Harpy Bow
MONSTER ONLY Harpy Shield
MONSTER ONLY Harpy Sword
MONSTER ONLY Harpy Sword Matriarch
MONSTER ONLY Harpy Unarmed
MONSTER ONLY Hylek Blowdart
MONSTER ONLY Hylek Net
MONSTER ONLY Hylek Spear
MONSTER ONLY Hylek Unarmed
MONSTER ONLY Inquest Bomb
MONSTER ONLY Inquest Dagger
MONSTER ONLY Inquest Focus
MONSTER ONLY Inquest Golem Unarmed Ranged
MONSTER ONLY Inquest Gun
MONSTER ONLY Inquest Hammer
MONSTER ONLY Inquest Harpoon
MONSTER ONLY Inquest Mace
MONSTER ONLY Inquest Pistol
MONSTER ONLY Inquest Shield
MONSTER ONLY Inquest Speargun
MONSTER ONLY Inquest Sword
MONSTER ONLY Inquest Wrench
MONSTER ONLY Jotun Axe
MONSTER ONLY Jotun Greatsword
MONSTER ONLY Jotun Sword
MONSTER ONLY Jotun Torch
MONSTER ONLY Jotun Unarmed
MONSTER ONLY Krait Dagger
MONSTER ONLY Krait Focus
MONSTER ONLY Krait Javelin
MONSTER ONLY Krait Sword
MONSTER ONLY Krytan Axe
MONSTER ONLY Krytan Staff
MONSTER ONLY Krytan Sword
MONSTER ONLY Largos Dagger
MONSTER ONLY Largos Harpoon
MONSTER ONLY Largos Unarmed
MONSTER ONLY Nightmare Court Axe
MONSTER ONLY Nightmare Court Longbow
MONSTER ONLY Nightmare Court Mace
MONSTER ONLY Nightmare Court Scepter
MONSTER ONLY Nightmare Court Speargun
MONSTER ONLY Nightmare Court Staff
MONSTER ONLY Nightmare Court Torch
MONSTER ONLY Nightmare Court Warhorn
MONSTER ONLY Ogre Club
MONSTER ONLY Ogre Unarmed
MONSTER ONLY Ogre Unarmed Ranged
MONSTER ONLY Pirate Booze
MONSTER ONLY Pirate Dagger
MONSTER ONLY Pirate Greatsword
MONSTER ONLY Pirate Hammer
MONSTER ONLY Pirate Mace
MONSTER ONLY Pirate Pistol
MONSTER ONLY Pirate Rifle
MONSTER ONLY Pirate Shield
MONSTER ONLY Pirate Sword
MONSTER ONLY Pirate Torch
MONSTER ONLY Quaggan Spear
MONSTER ONLY Quaggan Unarmed
MONSTER ONLY Skritt Bottle
MONSTER ONLY Skritt Chain
MONSTER ONLY Skritt Crate
MONSTER ONLY Skritt Dagger
MONSTER ONLY Skritt Gear
MONSTER ONLY Skritt Rifle
MONSTER ONLY Skritt Shield
MONSTER ONLY Skritt Sword
MONSTER ONLY Skritt Unarmed
MONSTER ONLY Svanir Axe
MONSTER ONLY Svanir Bow
MONSTER ONLY Svanir Greatsword
MONSTER ONLY Svanir Hammer
MONSTER ONLY Svanir Shield
MONSTER ONLY Svanir Staff
MONSTER ONLY Toxic Krait Dagger
MONSTER ONLY Toxic Krait Focus
MONSTER ONLY Toxic Krait Javelin
MONSTER ONLY Toxic Krait Sword
MONSTER ONLY Toxic Sylvari Longbow
MONSTER ONLY Toxic Sylvari Mace
MONSTER ONLY Toxic Sylvari Pistol
MONSTER ONLY Toxic Sylvari Rifle
MONSTER ONLY Toxic Sylvari Staff
@H4tXt
Cave Ice 01
@H5v8Z
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-47,72-73,75,78,91-135
NavigationLinkDef
NavigationNodeDef
@HAroS
AudioDef
@HBMa7
Guild Progress WvW Escort 	1	2-3,5
Guild Progress WvW Capture Camp
Guild Progress WvW Capture Sentry 3
Guild Progress WvW Capture Sentry 5
@HCnaS
Mini Pet Mai Trin
Mini Pet Molten Firestorm
@HEero
Cave 01
@HFHhw
Valley Lost
@HFdqr
Commander Marker
@HPphx
Risen Dragon Story
@HRzCF
Cave 	2	1-3
Cave River 01
@HSq8f
Warrior
@HTwFj
Dungeon Dragon Story
Dungeon Dragon Story Arch
Dungeon Estate Story
Dungeon Estate Story Arch
Dungeon Furnace Story
Dungeon Furnace Story Arch
Dungeon Garden Story
Dungeon Garden Story Arch
Dungeon Shaman Story
Dungeon Test Estate Story
Dungeon Test Furnace Story
Dungeon Weapon Story
@HU+Rn
PvP Season 37
@HVxJ6
C2 Q1 Asura Butler
C2 Q2 Asura Butler
C2 Q4 Asura Butler
@HWeIS
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@HXFOY
NavigationNodeDef 	2	2-4
NavigationLinkDef
NavigationLinkDef 02
NavigationLinkDef 03
NavigationNodeDef
@HXbTl
Cinematic Test
@HXsRC
Intelligence Unchained Axe
Intelligence Unchained Greatsword
Intelligence Unchained Horn
Intelligence Unchained Mace
Intelligence Unchained Scepter
Intelligence Unchained Staff
@HZH01
Cave River 01
Cave River 02
@HcfWy
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@HdaBl
C7 Q1
C7 Q5
@Hhe+8
MapCinematic Achievement Regrown Gullet
@HmJcm
Wetland Grotto Guild Puzzle Huge
Wetland Grotto Guild Puzzle Large
Wetland Grotto Guild Puzzle Medium
Wetland Grotto Guild Puzzle Small
@HpTZ5
Eye Cotton Candy
Eye Cotton Candy Dark
Eye Cotton Candy Light
Eye Lime
Eye Lime Dark
Eye Lime Light
Eye Peach
Eye Peach Dark
Eye Peach Light
@HsHhT
MapCinematic Achievement Wetland Cape
@HxeJ2
Bundle Energy Potion
Bundle PvP Arrow Cart Controller
Bundle PvP Flame Ram Controller
Bundle PvP Kyhlo Trebuchet Controller
Bundle PvP Trebuchet Controller
@I+t4O
Item MTX Fishing Rod Geomantic
Item MTX Fishing Rod Golden Dragon
Item MTX Fishing Rod Jade Tech
Item MTX Fishing Rod Kraken's Grasp
Item MTX Fishing Rod Salmon Run
Item MTX Fishing Rod Shrine Guardian
Item MTX Fishing Rod Toy Duck
@I5/b4
Waterfall Large 	2	1-5
Waterfall Large Mist 	2	1-9
Waterfall Medium 	2	1-24
Waterfall Medium Mist 	2	1-7
Waterfall Thin 	2	1-3
Waterfall Thin Mist 	2	1-5
Waterfall Wall 	2	1-9
@I9cdD
Proficiency Engineer Hammer
Proficiency Engineer Mace
Proficiency Engineer Sword
Trait Engineer Utility Elixir S
@IA6o4
Achievement Adventure Beetle Feast Daily
Achievement Adventure Bugs in Branches Daily
Achievement Adventure Drone Race Daily
Achievement Adventure Flying Circus Daily
Achievement Adventure Sanctum Scramble Daily
Achievement Adventure Shooting Gallery Daily
@ICDLa
Forged Throw Bolas
@IDgg1
PvP Season 30
@IEalv
Recipe Gift of Energy
Recipe Gift of Lightning
@IGFyP
Cave 	2	1-3
@IGtbn
AoE Dalek
Buff QA Pillow Follow Target
Buff QA Pillow Follow Target Toggle
Dalek
QA Bamph
QA Bamph PBAoE
QA Pillow Follow Target
QA Pillow Follow Target Toggle
@IJwR+
Desert Palace DEPRECATED 	2	1-3
PvP Conquest Coast 	1	2-4
Alpine Crest Valley
Alpine Glacier Glacier
Alpine Glacier Sound North
Alpine Glacier Sound Northwest
Alpine Glacier Sound Slope
Alpine Glacier Sound South
Alpine Glacier Sound West
Alpine Powder Slope
Alpine Powder Valley
Alpine Slope Griffon
Desert River Augury Rock
Dragon Ball Arena
PvP Conquest Brand
PvP Conquest Coast
PvP Conquest Coliseum
PvP Conquest Forest
PvP Conquest Golem
PvP Conquest Icelake
PvP Conquest Vine
PvP Conquest Wall
Regrown Ashford Wall
Regrown Brand Brand North
Regrown Brand Brand South
Regrown Brand Wall
Regrown Citadel Arena
Regrown Gullet Brand South
Regrown Range Wall
Risen Cliff Bay East
Risen Cliff Bay North
Risen Cliff Bay West
Risen Cliff Cliff
Sector Bay East
Sector Bay West
Valley Claw Bay West
Valley Coast Forest
Valley Hill Cliff
Valley Hill Forest
Wetland Bayou Bay North
Wetland Bayou Hill
Wetland Bayou Jungle
Wetland Cape Bay East
Wetland Cape Bay North
Wetland Cape Bay West
WvW Center Fields East
WvW Center Fields North
WvW Center Fields West
@IKy1w
Bloomhunger Leap 	2	1-4
Bloomhunger Pound 	2	1-4
@IL4uK
Regrown Brand Engineer Mace
Transformation Event Range Ice Leap
@INmF5
Forged Sharpshooter Intelligence
@IR/h5
Recipe Dagger Precursor T	1	1-3
Trophy Acrid Jelly
Trophy Blasting Powder
Trophy Caustic Paste
Trophy Combustive Substance
Trophy Corrosive Paste
Trophy Cryo Dust
Trophy Dagger Blade Requisition
Trophy Dagger Hilt Requisition
Trophy Destructive Substance
Trophy Fire Core
Trophy Flame Jelly
Trophy Fumes
Trophy Gelid Paste
Trophy Ice Shard
Trophy Icy Core
Trophy Materials Aetherblade
Trophy Materials Asura
Trophy Materials Dwarven
Trophy Materials Orrian
Trophy Materials Zuhl
Trophy Miasma
Trophy Power Core
Trophy Putrid Ichor
Trophy Searing Concoction
Trophy Smouldering Concoction
Trophy Swamp Gas
Trophy Volatile Compound
@IXofF
Forged Officer Charge
@IZcuD
Quest Charr Tank Spray
Quest Charr Tank Torch
@IbemN
Buff Spirit Quest Tonic
@IeB3+
Alpine Cascades
@ImWFt
Cave 01
Cave 02
Cave Ice 03
@IrJvZ
Unused Fossil 	1	1-5
Unused Thorn 	1	1-5
Material Pigment Black
Material Pigment Blue
Material Pigment Brown
Material Pigment Green
Material Pigment Orange
Material Pigment Purple
Material Pigment Red
Material Pigment White
Material Pigment Yellow
@IrVzZ
Buff Mount Open Access
@IwMqX
Player Mount
@IxKu3
Cave Ice 01
@Iy1da
Proficiency Necromancer Greatsword
Proficiency Necromancer Pistol
Proficiency Necromancer Rifle
Proficiency Necromancer Sword
Proficiency Necromancer Torch
@Iyxc6
Infinite Molten Dredge Rifle
Infinite Molten Dredge Unarmed
MONSTER ONLY Infinite Molten Dredge Rifle
MONSTER ONLY Infinite Molten Dredge Shield
MONSTER ONLY Infinite Molten Dredge Unarmed
MONSTER ONLY Infinite Molten Flame Legion Axe
MONSTER ONLY Infinite Molten Flame Legion Bow
@J/K1b
Mini Avatar of the Tree
Mini Belinda
Mini Drooburt's Ghost
Mini Monkey King
Mini Mordrem Husk
Mini Mordrem Troll
Mini Pact Airship
Mini Sand Giant
Mini Spirit Tiger
@J0szS
Tome of Courage 	2	1-4
Tome of Wrath 	2	1-4
Fury
Health
Might
Protection
Swiftness
@J7VKV
MONSTER ONLY Ascalon Axe
MONSTER ONLY Ascalon Bow
MONSTER ONLY Ascalon Dagger
MONSTER ONLY Ascalon Focus
MONSTER ONLY Ascalon Greatsword
MONSTER ONLY Ascalon Hammer
MONSTER ONLY Ascalon Mace
MONSTER ONLY Ascalon Scepter
MONSTER ONLY Ascalon Shield
MONSTER ONLY Ascalon Staff
MONSTER ONLY Ascalon Sword
@J7jsa
Forged Shieldbearer Intelligence
@JCALF
Mini Aurene Hatchling
Mini Bloodstone Elemental
Mini Chicken
Mini Hablion
Mini Holographic Taimi
Mini Jade Construct
Mini Lava Elemental
Mini Owl Griffon Hatchling
Mini Quaggan Arctic
Mini Rolling Devil
@JFlT/
PvP Season 38
@JFqRD
Cave 	2	1-10
Cave Ice 01
Cave Machine 02
Cave Skritt 01
@JG42e
Wild Delta
Wild Island
Wild Maw
Wild Ruins
@JJjSo
UNUSED
UNUSED 02
@JLFu6
Skin Corrupted Hero Axe
Skin Corrupted Hero Dagger
Skin Corrupted Hero Focus
Skin Corrupted Hero Greatsword
Skin Corrupted Hero Hammer
Skin Corrupted Hero Harpoon
Skin Corrupted Hero Mace
Skin Corrupted Hero Pistol
Skin Corrupted Hero Rifle
Skin Corrupted Hero Scepter
Skin Corrupted Hero Shield
Skin Corrupted Hero Staff
Skin Corrupted Hero Sword
Skin Corrupted Hero Torch
Skin Corrupted Hero Warhorn
@JPIeQ
Cave 01
Cave Chains 02
Cave Chains 03
@JU2PQ
Cave 01
@JWTOa
PvP Season 16
@JXFaw
Bar Brawl Unarmed
Norn Bear Form
Player Catapult Test
@Jakwh
Cave 01
Cave 02
@JcNsK
Branded Awakened Archer Intelligence
@JdZE1
Dye Enameled Amenity
Dye Enameled Banana
Dye Enameled Brass
Dye Enameled Morning Glory
Dye Enameled Onset
Dye Enameled Strawberry
@Jeb6y
Quest Desert Beta
@Jhla5
Affinity Karka
Team Karka
@Jhrjm
C1 Q1 Human
@JjLX1
Achievement Title Anvil Rock
Achievement Title Blackgate
Achievement Title Borlis Pass
Achievement Title Crystal Desert
Achievement Title Darkhaven
Achievement Title Devona's Rest
Achievement Title Dragonbrand
Achievement Title Ehmry Bay
Achievement Title Eredon Terrace
Achievement Title Ferguson's Crossing
Achievement Title Fort Aspenwood
Achievement Title Gate of Madness
Achievement Title Henge of Denravi
Achievement Title Isle of Janthir
Achievement Title Jade Quarry
Achievement Title Kaineng
Achievement Title Maguuma
Achievement Title Northern Shiverpeaks
Achievement Title Sea of Sorrows
Achievement Title Sorrow's Furnace
Achievement Title Stormbluff Isle
Achievement Title Tarnished Coast
Achievement Title Yak's Bend
Progress Title Anvil Rock
Progress Title Blackgate
Progress Title Borlis Pass
Progress Title Crystal Desert
Progress Title Darkhaven
Progress Title Devona's Rest
Progress Title Dragonbrand
Progress Title Ehmry Bay
Progress Title Eredon Terrace
Progress Title Ferguson's Crossing
Progress Title Fort Aspenwood
Progress Title Gate of Madness
Progress Title Henge of Denravi
Progress Title Isle of Janthir
Progress Title Jade Quarry
Progress Title Kaineng
Progress Title Maguuma
Progress Title Northern Shiverpeaks
Progress Title Sea of Sorrows
Progress Title Sorrow's Furnace
Progress Title Stormbluff Isle
Progress Title Tarnished Coast
Progress Title Yak's Bend
@Jl5Cz
Eye Brick
Eye Desolation
Eye Ember
Eye Forged
Eye Frostbite Green
Eye Viridian
@Jmy1P
Player Catapult Test
@Jopp4
Sky Vault Waypoint
@JqVGu
Treasure Map
@Jt4ns
Glacier Flamethrower 	1	1-3
@Jwzhb
MapCinematic Achievement Wetland Bayou
@JzC0t
PvP Season 25
@K+9oJ
Effect Glider Abaddon
Effect Glider Abaddon Asura
Effect Glider Abaddon Charr
Effect Glider Abaddon Norn
GliderSkin MTX Glider Abaddon
Item MTX Glider Abaddon
@K3CSN
Forged Officer Intelligence
@K5Fpz
Mini Pet Guild Blue Siege Golem
Mini Pet Guild Green Siege Golem
Mini Pet Guild Red Siege Golem
@K9QDh
Target
Target 02
Target 03
@KBx0j
Skin Serpent's Wrath Axe
Skin Serpent's Wrath Dagger
Skin Serpent's Wrath Focus
Skin Serpent's Wrath Greatsword
Skin Serpent's Wrath Hammer
Skin Serpent's Wrath Mace
Skin Serpent's Wrath Pistol
Skin Serpent's Wrath Rifle
Skin Serpent's Wrath Scepter
Skin Serpent's Wrath Shield
Skin Serpent's Wrath Spear
Skin Serpent's Wrath Staff
Skin Serpent's Wrath Sword
Skin Serpent's Wrath Torch
Skin Serpent's Wrath Warhorn
@KDmUh
Unused 	2	2-4,6-7
Unused
@KEzvC
Cave 01
@KKPFj
Cave Ice 01
@KLh93
Jungle Point 	1	105-110
@KO3w5
SAB Weapon Axe
SAB Weapon Axe Skin
SAB Weapon Dagger
SAB Weapon Dagger Skin
SAB Weapon Focus
SAB Weapon Focus Skin
SAB Weapon Greatsword
SAB Weapon Greatsword Skin
SAB Weapon Hammer
SAB Weapon Hammer Skin
SAB Weapon Long Bow
SAB Weapon Long Bow Skin
SAB Weapon Mace
SAB Weapon Mace Skin
SAB Weapon Pistol
SAB Weapon Pistol Skin
SAB Weapon Rifle
SAB Weapon Rifle Skin
SAB Weapon Scepter
SAB Weapon Scepter Skin
SAB Weapon Shield
SAB Weapon Shield Skin
SAB Weapon Short Bow
SAB Weapon Short Bow Skin
SAB Weapon Staff
SAB Weapon Staff Skin
SAB Weapon Sword
SAB Weapon Sword Skin
SAB Weapon Torch
SAB Weapon Torch Skin
SAB Weapon Warhorn
SAB Weapon Warhorn Skin
@KPrwd
Skin WvW Triumphant Heavy Boots
Skin WvW Triumphant Heavy Coat
Skin WvW Triumphant Heavy Gloves
Skin WvW Triumphant Heavy Helm
Skin WvW Triumphant Heavy Leggings
Skin WvW Triumphant Heavy Shoulders
Skin WvW Triumphant Hero's Heavy Boots
Skin WvW Triumphant Hero's Heavy Coat
Skin WvW Triumphant Hero's Heavy Gloves
Skin WvW Triumphant Hero's Heavy Helm
Skin WvW Triumphant Hero's Heavy Leggings
Skin WvW Triumphant Hero's Heavy Shoulders
Skin WvW Triumphant Hero's Light Boots
Skin WvW Triumphant Hero's Light Coat
Skin WvW Triumphant Hero's Light Gloves
Skin WvW Triumphant Hero's Light Helm
Skin WvW Triumphant Hero's Light Leggings
Skin WvW Triumphant Hero's Light Shoulders
Skin WvW Triumphant Hero's Medium Boots
Skin WvW Triumphant Hero's Medium Coat
Skin WvW Triumphant Hero's Medium Gloves
Skin WvW Triumphant Hero's Medium Helm
Skin WvW Triumphant Hero's Medium Leggings
Skin WvW Triumphant Hero's Medium Shoulders
Skin WvW Triumphant Light Boots
Skin WvW Triumphant Light Coat
Skin WvW Triumphant Light Gloves
Skin WvW Triumphant Light Helm
Skin WvW Triumphant Light Leggings
Skin WvW Triumphant Light Shoulders
Skin WvW Triumphant Medium Boots
Skin WvW Triumphant Medium Coat
Skin WvW Triumphant Medium Gloves
Skin WvW Triumphant Medium Helm
Skin WvW Triumphant Medium Leggings
Skin WvW Triumphant Medium Shoulders
@KRHv6
Skin Exotic Jade Tech Heavy Boots
Skin Exotic Jade Tech Heavy Coat
Skin Exotic Jade Tech Heavy Gloves
Skin Exotic Jade Tech Heavy Helm
Skin Exotic Jade Tech Heavy Leggings
Skin Exotic Jade Tech Heavy Shoulders
Skin Exotic Jade Tech Light Boots
Skin Exotic Jade Tech Light Coat
Skin Exotic Jade Tech Light Gloves
Skin Exotic Jade Tech Light Helm
Skin Exotic Jade Tech Light Leggings
Skin Exotic Jade Tech Light Shoulders
Skin Exotic Jade Tech Medium Boots
Skin Exotic Jade Tech Medium Coat
Skin Exotic Jade Tech Medium Gloves
Skin Exotic Jade Tech Medium Helm
Skin Exotic Jade Tech Medium Leggings
Skin Exotic Jade Tech Medium Shoulders
@KS9iN
Lurk Water Djinn
Unlurk Water Djinn
Water Djinn Intelligence
@KU1Ai
Virtuoso Chant 	2	1-5
Virtuoso Dagger 	2	1-3
Virtuoso Utility 	2	1-3,5-6
Virtuoso Heal
@KVBNb
Chatter Aetherblade 	2	1-4
Chatter Caithe
@KWhNo
Transformation Desert Oasis Player Makeshift Bow
Transformation Desert Oasis Player Makeshift Hammer
Transformation Desert Oasis Player Makeshift Shield
Transformation Desert Oasis Player Training Bow
Transformation Desert Oasis Player Training Hammer
Transformation Desert Oasis Player Training Shield
@Ki8Uf
Reticle Blue
Reticle Cyan
Reticle Green
Reticle Indigo
Reticle Magenta
Reticle Maroon
Reticle Orange
Reticle Purple
Reticle Red
Reticle White
Reticle Yellow
@Kk4p2
Unused Skill A
Unused Skill B
Unused Skill C
Unused Skill D
Unused Skill E
Unused Skill F
Unused Skill G
Unused Skill H
Unused Skill I
Unused Skill J
Unused Skill K
Unused Skill L
Unused Skill M
Unused Skill N
Unused Skill O
Unused Skill P
Unused Skill Q
Unused Skill R
Unused Skill S
Unused Skill T
Unused Skill U
Unused Skill V
Unused Skill W
Unused Skill X
Unused Skill Y
Unused Skill Z
@Kn7RO
Badge PvP 	2	1-6
Badge PvP Bracket 	2	1-5
@KsKYh
Progress Achievement Desert River Champion Bounties
Progress Achievement Desert River Legendary Bounties
@KtivW
Skin MTX Hydra Staff
Skin MTX Vermilion Staff
@KwHUN
Dragon - Coral Axe
Dragon - Coral Greatsword
Dragon - Coral Scepter
Dragon - Coral Staff
Dragon - Coral Warhorn
@Kwyas
Item MTX Glider Skyscale Squadron
@Ky+Oj
Audio Water 01
Audio Water 02
Cave 01
@KyMl6
Cave 01
@L31Cm
Bundle Catapult Blueprint Infinite
Catapult Blueprint Infinite
WvW Catapult Blueprint Bundle Infinite
@L3KVP
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@LA1fb
Dye Exclusive Blue Whale
Dye Exclusive Daybreak
Dye Exclusive Glossy Black
Dye Exclusive Midnight Bronze
Dye Exclusive Rose Gold
Dye Exclusive Silver Satin
@LF0ji
Dye Bloody Red
Dye Destroyer Orange
Dye Incandescent
Dye Magma
Dye Scorched
Dye Sunfire Lava
@LGXK6
Dye Exclusive Garnet
Dye Exclusive Infernal
Dye Exclusive Red Lion
Dye Exclusive Watermelon
@LHPpv
Cave 01
@LMmN5
AchievementCategory Desert General
AchievementCategory Desert Highlands
AchievementCategory Desert Oasis
AchievementCategory Desert Palace
AchievementCategory Desert River
AchievementCategory Desert Specializations
AchievementCategory Desert Torment
@LPwKO
Mordrem Vinetooth Stalk
Mordrem Vinetooth Stalk Buff
@LS0SI
Activity Halloween Mad King Tower
@LTkVD
Mini Pet Wintersday Doll
Mini Pet Wintersday Ventari
@LVesm
Mute Hologram 	2	1-72
Mute Lab 	2	1-5
@LXKzi
MONSTER ONLY Volatile Destroyer Unarmed
@LZM5S
Skin Bundle Bar Brawl Abaddon Absinthe
Skin Bundle Bar Brawl Balthazar Brew
Skin Bundle Bar Brawl Broken Bottle
Skin Bundle Bar Brawl Dwayna Draft
Skin Bundle Bar Brawl Empty Bottle
Skin Bundle Bar Brawl Grenth Grog
Skin Bundle Bar Brawl Keg
Skin Bundle Coin Smoke Bomb
Skin Bundle Common Cattle Prod
Skin Bundle Common Cow Pie
Skin Bundle Common Egg Skale
Skin Bundle Common Frying Pan
Skin Bundle Common Oakheart Branch
Skin Bundle Common Ogre Pet Horn
Skin Bundle Common Order of Whispers Spy Kit
Skin Bundle Common Spider Web
Skin Bundle Energy Potion
Skin Bundle Event Alpine Dolyak Treat
Skin Bundle Event Alpine Dredge Molachev Cocktail
Skin Bundle Event Alpine Dredge Ore Refined
Skin Bundle Event Alpine Dredge Ore Unrefined
Skin Bundle Event Alpine Dredge Sniper Rifle
Skin Bundle Event Alpine Dwarven Artifact
Skin Bundle Event Alpine Seraph Care Package
Skin Bundle Event Alpine Smoke Bomb
Skin Bundle Event Regrown Ale Mug
Skin Bundle Event Regrown Ascalonian Wine Bottle
Skin Bundle Event Regrown Flower
Skin Bundle Event Regrown Lashtail Devourer Egg
Skin Bundle Event Regrown Meat On A Stick
Skin Bundle Event Regrown Metal Detector
Skin Bundle Event Regrown Yellow Gentian Flower
Skin Bundle Event Valley Apple
Skin Bundle Event Valley Fishing Pole
Skin Bundle Event Valley Headland Harpy Egg
Skin Bundle Event Valley Truffle
Skin Bundle Gullet Ascalon Dagger
Skin Bundle Gullet Ascalon Greatsword
Skin Bundle Gullet Ascalon Mace
Skin Bundle Gullet Ascalon Sword
Skin Bundle Thief Axe
Skin Bundle Thief Bone
Skin Bundle Thief Chain
Skin Bundle Thief Coral Shard
Skin Bundle Thief Crystal Shard
Skin Bundle Thief Feathers
Skin Bundle Thief Gear
Skin Bundle Thief Gunk
Skin Bundle Thief Hammer
Skin Bundle Thief Ice Shard
Skin Bundle Thief Mace
Skin Bundle Thief Rifle
Skin Bundle Thief Rusty Scrap
Skin Bundle Thief Scale
Skin Bundle Thief Scepter
Skin Bundle Thief Seed Pod
Skin Bundle Thief Skull
Skin Bundle Thief Staff
Skin Bundle Thief Tentacle
Skin Bundle Thief Tooth
Skin Bundle Thief Torch
Skin Bundle Thief Venom Sack
Skin Bundle Thief Vine
@LavKz
Alpine Delves
@LbKb1
Progress Zojja's Journal
Progress Zojja's Journal Devastated Garenhoff
Progress Zojja's Journal Droknar's Light
Progress Zojja's Journal Rata Novus
@Ld/Sq
Waterfall Thin 	2	1-3
Waterfall Thin Mist 	2	1-5
Waterfall Wall 	2	1-9
@LfHHo
AchievementCategory Bonus Event Summer Game Fest
@Ljwa3
Cave 01
@LnTwe
Achievement Desert Oasis Bleached Bones
Achievement Desert Oasis Lore Book
Achievement Desert Oasis Makeshift Weaponsmith
Achievement Desert Oasis Mount Race
@LnxYi
Prototype Beam Blue
Prototype Beam Green
Prototype Beam Red
Prototype Projectile Blue
Prototype Projectile Green
Prototype Projectile Red
@Lvuyn
Undead Chicken Leap
Undead Chicken Shoot Egg
Undead Drake Breathe Ichor
Undead Drake Hatchling Bite
Undead Drake Hatchling Buff
Undead Drake Lay Eggs
Undead Wraith Ghostly Lunge
Undead Wraith Life Transfer
Undead Wraith Well of Darkness
@LzGa8
UNUSED
@M/lgc
Dye Exclusive Deep Jade
Dye Exclusive Energized Jade
Dye Exclusive Jade Balance
Dye Exclusive Jade Ink
Dye Exclusive Verdant Jade
Dye Exclusive Warm Jadeite
@M1Ek2
Waterfall 	2	1-6
@M6Pxb
Dye Exclusive Core Ice
Dye Exclusive Eternal Ice
Dye Exclusive Frostbite Blue
Dye Exclusive Frostbite Green
@MBPdH
Bundle Sport Invis
Bundle Sport Invis Practice
Zombie Alpha Transform Weapon
@MHoKD
Shirt Hoodie Casual
Shirt Hoodie Designer
Shirt Ruched Cherry Blossom
Shirt Ruched Country Lace
Shirt Ruched Ornate
Shirt Silk Brocade
Shirt Silk Striped
Transmutation Splitter
@MI6Ql
PvP Season 08
@MInbp
Mini Roller Beetle
@MMmAe
Dye Aqua Satin
Dye Blue Orchid
Dye Magenta
Dye Pumpkin Orange
Dye Ruby Red
Dye Slime Green
@MPLic
UNUSED
@MTVSW
Jungle Point 	1	205-209
@MWxui
Title WvW Season 	2	1-3
@Ma4ZY
Jubilee Champion Axe
Jubilee Champion Hammer
Jubilee Champion Shield
Jubilee Champion Sword
@Mji3S
DELETE
@MmK2D
Boss
Breakable
Campfire
Caster
Crop
Destination
Minion
Support
@MnQUE
AchievementCategory Daily Bloodstone Fen
@Mna6U
Forged Shieldbearer Double Strike
@MpnE6
Campfire 	2	1-4
@MrAAu
MapCinematic Adventure Beetle Feast
MapCinematic Adventure Bugs in Branches
MapCinematic Adventure Drone Race
MapCinematic Adventure Flying Circus
MapCinematic Adventure Sanctum Scramble
MapCinematic Adventure Shooting Gallery
@MvXmu
C6 Q	1	2,5,7
@N03NX
Infinite Cosmic
Infinite Dredge
Infinite Grawl
Infinite Hub
Infinite Molten
Infinite Sky
Infinite Snow
Infinite Underwater
@N6wWL
Gadget Dredge Mace
Gadget Dredge Rifle
Gadget Dredge Staff
Gadget Dredge Sword
Gadget Jotun Greatsword
Gadget Skritt Bottle
Gadget Skritt Chain
Gadget Skritt Gear
Inquest Turret Rifle
Nightmare Court Roots
@NAdcJ
Jungle Mordrem Husk
Jungle Mordrem Husk Veteran
Jungle Mordrem Vinetooth Veteran
Mini Pet Wyvern
@NBxXF
Transform Chak Drone
Transform Chak Slinger
Transform Chak Zapper
Transform Exalted Caster
Transform Mordrem Husk
Transform Mordrem Thrasher
@NEBxF
NavigationLinkDef 	2	2-184,187-355,359,367,369,372-397,399-424,427-432,434-446,448-449,451-543,545-571,573,578-582,584-597
NavigationNodeDef 	2	2-105,107-223,227-247,249-253,255-268,270-272,274-293,296-301,305-317,319-330,332-369,371-383,387,391-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@NEGpe
Air Djinn Intelligence
@NLTYz
Recipe Sword Precursor T	1	1-3
Recipe Capacitive Bottle
Trophy Archdiviner Talisman
Trophy Ascalonian Relic
Trophy Bottle Aetherblade Cannon Energy
Trophy Bottle Aetherblade Energy
Trophy Bottle Conductosphere Essence
Trophy Bottle Elemental Energy
Trophy Bottle Frizz Energy
Trophy Bottle Goemm Energy
Trophy Bottle Inquest Energy
Trophy Bottle Inquest Golem Mark II Energy
Trophy Bottle Jade Energy
Trophy Bottle Oola Energy
Trophy Bottle Reactor Energy
Trophy Bottle Sectoid Energy
Trophy Bottle Shatterer Energy
Trophy Bottle Spekk Energy
Trophy Bottle Thaumanova Energy
Trophy Bottle Uncategorized Energy
Trophy Bottle Vexa Energy
Trophy Orrian Relic
@NNrog
DEPRECATED
Progress Achievement Desert Highlands Bleeding Heart
Progress Achievement Desert Highlands Carrot Hunt
Progress Achievement Desert Highlands Champion Bounties
Progress Achievement Desert Highlands Legendary Bounties
Progress Achievement Desert Highlands Lost Dolyak
Progress Achievement Desert Highlands Smashing
@NPMqs
PvP Light Ray Blue
PvP Light Ray Red
PvP Light Ray White
@NRKXB
Jade Battery
@NRwvu
Location Camera 	2	1-10
@NT1rA
Buff Itzel Spirit Poison
@NdciX
Progress Reward Track Jade
Progress Reward Track Jade Deep
@NdeGR
Dye Exclusive Canopy
Dye Exclusive Green Lion
Dye Exclusive Growth
Dye Exclusive Underworld
@NkieB
Bundle Event Valley Lost Boulder
@NliX7
Undead Chicken
Undead Drake Hatchling Summoned
@Nr5id
Mini Pet Clockheart
Mini Pet Ghost Carlotta
@NxHV4
Effect Glider Branded
Effect Glider Branded Asura
Effect Glider Branded Charr
Effect Glider Branded Norn
GliderSkin MTX Glider Branded Wings
Item MTX Glider Branded Wings
@Nz0eD
Eye Aquamarine
Eye Banana
Eye Campfire
Eye Magenta
Eye Tangerine
@O08vI
Regal Banner of Major Experience
Regal Banner of Major Healing
Regal Banner of Major Karma
Regal Banner of Major Magic Find
Regal Banner of Major Power
Regal Banner of Major Precision
Regal Banner of Major Toughness
Regal Banner of Major Vitality
@O1nBS
Clockwork Nightmare Champion
Clockwork Nightmare Champion Summoned
Clockwork Nightmare Veteran
Clockwork Skelk
Clockwork Skelk Summoned
Clockwork Skelk Veteran
Clockwork Skelk Veteran Summoned
@O8UyG
Homestead Island 	1	0-3
Homestead Kodan 	1	0-3
@OCRNM
Item MTX Glider Bat Wings
Item MTX Glider Black Feather Wings
Item MTX Glider Crystal Arbiter
Item MTX Glider Exalted
Item MTX Glider White Feather Wings
@ODsoW
Halloween
@OEsUG
Transform Branded Charr
Transform Branded Devourer
Transform Branded Griffon
Transform Branded Minotaur
Transform Branded Ogre
Transform Branded Wyvern
@OHD2A
Currency
Dye Refund
Item Collections
@OKV4M
Hair Aqua
Hair Banana
Hair Cherry
Hair Seaweed Green
Hair Shamrock
Hair Tangerine
@OKnHG
Jungle Point 	3	1-20
@OLkLC
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@ONMu/
Ranger Pet Armor Fish
Ranger Pet Bird Eagle
Ranger Pet Bird Hawk
Ranger Pet Bird Owl
Ranger Pet Bird Raven
Ranger Pet Bird White Raven
Ranger Pet Devourer Carrion
Ranger Pet Devourer Lashtail
Ranger Pet Devourer Whiptail
Ranger Pet Drake Ice
Ranger Pet Drake Marsh
Ranger Pet Drake Reef
Ranger Pet Drake River
Ranger Pet Drake Salamander
Ranger Pet Jellyfish Blue
Ranger Pet Jellyfish Rainbow
Ranger Pet Jellyfish Red
Ranger Pet Moa Black
Ranger Pet Moa Blue
Ranger Pet Moa Pink
Ranger Pet Moa Red
Ranger Pet Moa White
Ranger Pet Pig Boar
Ranger Pet Pig Pig
Ranger Pet Pig Siamoth
Ranger Pet Pig Warthog
Ranger Pet Plant Iboga
Ranger Pet Plant Jacaranda
Ranger Pet Sand Shark
Ranger Pet Shark
Ranger Pet Spider Black Widow
Ranger Pet Spider Cave
Ranger Pet Spider Forest
Ranger Pet Spider Jungle
@OOKo2
Cave 01
@OOjwz
Achievement Dragon Bash Weekly
Achievement Dragon Bash Zhaitaffy
AchievementCategory Dragon Bash Daily
AchievementCategory Dragon Bash General
Progress Achievement Dragon Bash Weekly
@ORms5
Aetherblade Megalaser
@OT0Hv
MONSTER ONLY NPC Dwarven Axe
MONSTER ONLY NPC Dwarven Dagger
MONSTER ONLY NPC Dwarven Hammer
MONSTER ONLY NPC Dwarven Shield
MONSTER ONLY NPC Dwarven Staff
@OWcJ9
Blade Throw
Manipulation
Mantra
Mantra Active
Phantasm
Shatter
@OZnfE
Guild Banner Tonic
@OiLYX
Jungle Point 	3	51-69,75-80
@OiXtb
AchievementCategory Bonus Event Dungeon Rush
MapCinematic Bonus Dungeon Rush
@Oimhq
PvP Season 09
@On4Zs
PvP Prize Package
@OrWCq
Sand Shark Pet 	2	1-3
Serpent Pet 	2	1-3
@Os5Wv
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@Ot+pv
Cost Initiative
Deception
Dodge
Sneak Attack
Stolen Bundle
Trick
Venom
@Ot9w0
Effect Glider Griffon Hatchling
Effect Glider Griffon Hatchling Asura
Effect Glider Griffon Hatchling Charr
Effect Glider Griffon Hatchling Norn
@OtsWI
Bundle Dungeon Furnace Rock
@Ovpy4
Skin MTX Braham Shield
Skin MTX Kasmeer Staff
@Owa8j
Mesmer Elite Morph Moa
@OwfjB
Recipe Axe Precursor T	1	1-3
Recipe Jar Crystal
Recipe Jar Destroyer
Recipe Jar Glacial
Recipe Jar Ice
Trophy Ice Blue
Trophy Ice Elemental
Trophy Ice Fireheart
Trophy Ice Frostgate
Trophy Ice Frostgorge
Trophy Ice Gendarran
Trophy Ice Icebound
Trophy Ice Snowblind
Trophy Ice Snowden
Trophy Ice Timberline
Trophy Ice Translucent
Trophy Ice Tribulation
Trophy Ice Wayfarer
Trophy Ice Zuhl
@P+qCA
Revenant Scepter 01A
Revenant Scepter 01B
Revenant Scepter 01C
Revenant Scepter 02
Revenant Scepter 03
@P82gN
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@P867t
Escort
Harpy
@P8Qsd
MONSTER ONLY Corrupted Norn Sword
MONSTER ONLY Corrupted Wolf Unarmed
MONSTER ONLY Elemental Earth Unarmed
MONSTER ONLY Elemental Fire Unarmed
MONSTER ONLY Elemental Ice Unarmed
MONSTER ONLY Elemental Lightning Unarmed
MONSTER ONLY Fleshreaver Unarmed
MONSTER ONLY Ooze Blue Unarmed
MONSTER ONLY Ooze Green Unarmed
MONSTER ONLY Ooze Unarmed
MONSTER ONLY Ooze Yellow Unarmed
MONSTER ONLY Skelk Unarmed
MONSTER ONLY Undead Abomination Hammer
MONSTER ONLY Undead Axe
MONSTER ONLY Undead Chicken Unarmed
MONSTER ONLY Undead Coral Axe
MONSTER ONLY Undead Coral Dagger
MONSTER ONLY Undead Coral Greatsword
MONSTER ONLY Undead Coral Pistol
MONSTER ONLY Undead Coral Rifle
MONSTER ONLY Undead Coral Scepter Trident
MONSTER ONLY Undead Coral Shield
MONSTER ONLY Undead Coral Staff
MONSTER ONLY Undead Coral Sword
MONSTER ONLY Undead Coral Warhorn
MONSTER ONLY Undead Dagger
MONSTER ONLY Undead Drake Hatchling Unarmed
MONSTER ONLY Undead Drake Unarmed
MONSTER ONLY Undead Focus
MONSTER ONLY Undead Giant Unarmed
MONSTER ONLY Undead Grub Unarmed
MONSTER ONLY Undead Hammer
MONSTER ONLY Undead Hammer Spear
MONSTER ONLY Undead Harpy Shield
MONSTER ONLY Undead Harpy Sword
MONSTER ONLY Undead Harpy Unarmed
MONSTER ONLY Undead Hylek Blowdart
MONSTER ONLY Undead Hylek Unarmed
MONSTER ONLY Undead Polearm
MONSTER ONLY Undead Scepter
MONSTER ONLY Undead Scepter Trident
MONSTER ONLY Undead Shark Unarmed
MONSTER ONLY Undead Shield
MONSTER ONLY Undead Spectral Hammer
MONSTER ONLY Undead Spectral Shield
MONSTER ONLY Undead Spectral Sword
MONSTER ONLY Undead Spider Unarmed
MONSTER ONLY Undead Staff
MONSTER ONLY Undead Sword
MONSTER ONLY Undead Torch
MONSTER ONLY Undead Unarmed
MONSTER ONLY Undead Wraith Unarmed
@PFnwa
Dye Exclusive Gladium
Dye Exclusive Godless
Dye Exclusive Searing
Dye Exclusive Tribune
Dye Exclusive Warband
@PGa/R
Skin PvP Glorious Heavy Boots
Skin PvP Glorious Heavy Coat
Skin PvP Glorious Heavy Gloves
Skin PvP Glorious Heavy Helm
Skin PvP Glorious Heavy Leggings
Skin PvP Glorious Heavy Shoulders
Skin PvP Glorious Light Boots
Skin PvP Glorious Light Coat
Skin PvP Glorious Light Gloves
Skin PvP Glorious Light Helm
Skin PvP Glorious Light Leggings
Skin PvP Glorious Light Shoulders
Skin PvP Glorious Medium Boots
Skin PvP Glorious Medium Coat
Skin PvP Glorious Medium Gloves
Skin PvP Glorious Medium Helm
Skin PvP Glorious Medium Leggings
Skin PvP Glorious Medium Shoulders
Skin PvP Starter Elementalist Boots
Skin PvP Starter Elementalist Coat
Skin PvP Starter Elementalist Gloves
Skin PvP Starter Elementalist Helm
Skin PvP Starter Elementalist Leggings
Skin PvP Starter Elementalist Shoulders
Skin PvP Starter Engineer Boots
Skin PvP Starter Engineer Coat
Skin PvP Starter Engineer Gloves
Skin PvP Starter Engineer Helm
Skin PvP Starter Engineer Leggings
Skin PvP Starter Engineer Shoulders
Skin PvP Starter Guardian Gloves
Skin PvP Starter Guardian Shoulders
Skin PvP Starter Mesmer Boots
Skin PvP Starter Mesmer Coat
Skin PvP Starter Mesmer Gloves
Skin PvP Starter Mesmer Helm
Skin PvP Starter Mesmer Leggings
Skin PvP Starter Mesmer Shoulders
Skin PvP Starter Necromancer Boots
Skin PvP Starter Necromancer Coat
Skin PvP Starter Necromancer Gloves
Skin PvP Starter Necromancer Helm
Skin PvP Starter Necromancer Leggings
Skin PvP Starter Necromancer Shoulders
Skin PvP Starter Ranger Boots
Skin PvP Starter Ranger Coat
Skin PvP Starter Ranger Gloves
Skin PvP Starter Ranger Helm
Skin PvP Starter Ranger Leggings
Skin PvP Starter Ranger Shoulders
Skin PvP Starter Thief Boots
Skin PvP Starter Thief Coat
Skin PvP Starter Thief Gloves
Skin PvP Starter Thief Helm
Skin PvP Starter Thief Leggings
Skin PvP Starter Thief Shoulders
@PWaeM
Necromancer Blood Fiend Shoot
Necromancer Bone Fiend Shoot
Necromancer Bone Minion Slash
Necromancer Jagged Horror Slash
Necromancer Shambling Horror Slash
Necromancer Unstable Horror Slash
@PYkwb
Hair Ash
Hair Dark Ash
Hair Light Ash
Hair Moonlight Ash
@PdVhs
Plated Rare Axe
Plated Rare Dagger
Plated Rare Focus
Plated Rare Greatsword
Plated Rare Hammer
Plated Rare Mace
Plated Rare Pistol
Plated Rare Rifle
Plated Rare Scepter
Plated Rare Shield
Plated Rare Staff
Plated Rare Sword
Plated Rare Torch
Plated Rare Warhorn
@PfxGc
Norn Bear Form
Player Catapult Test
Player Norn Leopard Form
Player Norn Raven Form
Player Norn Wolf Form
@Pk/wW
Leyline Source 	2	4-6
@PkYxJ
SummonedCreature Garden Plant Wolf
@Pl/md
Dye Bubblegum
Dye Cherry Vanilla
Dye Lemon Sherbet
Dye Limesicle
Dye Orange Cream
Dye Taffy
@PqvS2
Skin Fishing Heavy Coat
Skin Fishing Heavy Helm
Skin Fishing Light Coat
Skin Fishing Light Helm
Skin Fishing Medium Coat
Skin Fishing Medium Helm
@Pt04G
Cave 01
@Pt45h
Audio Water
@PvLl9
Cave 01
@PxaqU
Regrown Ashford Guild Puzzle Huge
Regrown Ashford Guild Puzzle Large
Regrown Ashford Guild Puzzle Medium
Regrown Ashford Guild Puzzle Small
@Q+lx2
Blue Archer
Blue Defender
Blue Door Breaker
Blue Hero
Blue Supply
Red Archer
Red Defender
Red Door Breaker
Red Hero
Red Supply
@Q4ucT
PvP Season 03
@Q6x2G
Bloomhunger Jab 	2	1-4
@QBu3Z
Skin Dungeon Garden Light Boots
Skin Dungeon Garden Light Coat
Skin Dungeon Garden Light Gloves
Skin Dungeon Garden Light Helm
Skin Dungeon Garden Light Leggings
Skin Dungeon Garden Light Shoulders
Skin Dungeon Garden Medium Boots
Skin Dungeon Garden Medium Coat
Skin Dungeon Garden Medium Gloves
Skin Dungeon Garden Medium Leggings
Skin Dungeon Garden Medium Shoulders
@QEAX7
MONSTER ONLY Infinite Eparch Greatsword
@QHJCj
Cave 02
Cave 03
@QHPgo
Dye Afternoon Wine
Dye Deep Sea
Dye Light Viridian
Dye Mustard
Dye Pastel Lavender
Dye Slate
@QMlTB
Achievement Desert Highlands Bleeding Heart
Achievement Desert Highlands Carrot Hunt
Achievement Desert Highlands Lore Book
Achievement Desert Highlands Lost Dolyak
Achievement Desert Highlands Smashing
@QOWbr
MONSTER ONLY NPC Ebon Vanguard Bow
MONSTER ONLY NPC Ebon Vanguard Shield
MONSTER ONLY NPC Ebon Vanguard Sword
MONSTER ONLY NPC Ebon Vanguard Warhorn
@QPrZV
PvP Rewards Armor Back
PvP Rewards Armor Heavy
PvP Rewards Armor Light
PvP Rewards Armor Medium
PvP Rewards Axe
PvP Rewards Dagger
PvP Rewards Focus
PvP Rewards Greatsword
PvP Rewards Hammer
PvP Rewards Harpoon
PvP Rewards Longbow
PvP Rewards Mace
PvP Rewards Pistol
PvP Rewards Rifle
PvP Rewards Scepter
PvP Rewards Shield
PvP Rewards Shortbow
PvP Rewards Speargun
PvP Rewards Staff
PvP Rewards Sword
PvP Rewards Torch
PvP Rewards Trident
PvP Rewards Warhorn
@QS0og
Bundle PvP Mortar Controller
@QSRs4
PvP Season 35
@QTlUE
Cave Ice 	2	1-3
Cave Skritt 	2	1-3
Cave Machine 01
@QTrSV
Arrow Cart Blueprint Infinite
Bundle Arrow Cart Blueprint Infinite
WvW Arrow Cart Blueprint Bundle Infinite
@QWdTf
C8 Q	1	1,3,10,12-13
@QXdFp
GliderSkin MTX Seraph Wings
Item MTX Seraph Wings Backpack
Item MTX Seraph Wings Glider
Skin MTX Seraph Wings Backpack
@QXyrQ
Location Camera 	2	1-6
@QcMSz
Marker Rapid Content Merchant
@QfFr4
Dye Guiding Star
Dye Prismatic
Dye Quartz
Dye Vision
@QhElv
Achievement Title Abaddon's Mouth
Achievement Title Arborstone
Achievement Title Augury Rock
Achievement Title Aurora Glade
Achievement Title Baruch Bay
Achievement Title Blacktide
Achievement Title Desolation
Achievement Title Drakkar Lake
Achievement Title Dzagonur
Achievement Title Elona Reach
Achievement Title Far Shiverpeaks
Achievement Title Fort Ranik
Achievement Title Gandara
Achievement Title Gunnar's Hold
Achievement Title Jade Sea
Achievement Title Kodash
Achievement Title Miller's Sound
Achievement Title Piken Square
Achievement Title Ring of Fire
Achievement Title Riverside
Achievement Title Ruins of Surmia
Achievement Title Seafarer's Rest
Achievement Title Underworld
Achievement Title Vabbi
Achievement Title Vizunah Square
Achievement Title Whiteside Ridge
Progress Title Abaddon's Mouth
Progress Title Arborstone
Progress Title Augury Rock
Progress Title Aurora Glade
Progress Title Baruch Bay
Progress Title Blacktide
Progress Title Desolation
Progress Title Drakkar Lake
Progress Title Dzagonur
Progress Title Elona Reach
Progress Title Far Shiverpeaks
Progress Title Fort Ranik
Progress Title Gandara
Progress Title Gunnar's Hold
Progress Title Jade Sea
Progress Title Kodash
Progress Title Miller's Sound
Progress Title Piken Square
Progress Title Ring of Fire
Progress Title Riverside
Progress Title Ruins of Surmia
Progress Title Seafarer's Rest
Progress Title Underworld
Progress Title Vabbi
Progress Title Vizunah Square
Progress Title Whiteside Ridge
@QkO8x
InstanceEntry Raid Training
InstanceEntry Raid Training Eye
@QlUtY
Dye Exclusive Anguish
Dye Exclusive Gloom
Dye Exclusive Predation
Dye Exclusive Savage
Dye Exclusive Torment
Dye Exclusive World Ender
@QnIZl
DEPRECATED ITEM 	3	1-6
@QqtDU
Skill Jungle Gold Priory Bramble Sanctuary
@QsEuj
Bandit Bow
@Qx/Cm
DELETE 	2	1-9
@Qywrd
Buff Sandcastle Tower Tier 	1	1-4
@Qyyft
Marker MTX Skyscale Toy
@R+hS1
Cave 	2	1-4
Cave Ice 01
@R0+2p
Item MTX Glider Lightbinder
@RAJX7
Glider Grasping Phantom
Glider Ugly Wool
GliderSkin MTX Glider Alchemist
GliderSkin MTX Glider Arachnid
GliderSkin MTX Glider Bat Wings
GliderSkin MTX Glider Beastslayer
GliderSkin MTX Glider Black Feather Wings
GliderSkin MTX Glider Bloodstone
GliderSkin MTX Glider Branded Relic
GliderSkin MTX Glider Bubble
GliderSkin MTX Glider Celestial Rooster
GliderSkin MTX Glider Citadel Assault
GliderSkin MTX Glider Classical
GliderSkin MTX Glider Crystal Arbiter
GliderSkin MTX Glider Cube Matrix
GliderSkin MTX Glider Draconic Wings
GliderSkin MTX Glider Dragon Fireworks
GliderSkin MTX Glider Electromagnetic Descender
GliderSkin MTX Glider Equinox Wings
GliderSkin MTX Glider Etherbound Glider
GliderSkin MTX Glider Exalted
GliderSkin MTX Glider Floral
GliderSkin MTX Glider Flying Boar Glider
GliderSkin MTX Glider Frostfire
GliderSkin MTX Glider Glacial
GliderSkin MTX Glider Hawk Wings
GliderSkin MTX Glider Ironclad
GliderSkin MTX Glider Legion Jetpack
GliderSkin MTX Glider Lightbinder Blades
GliderSkin MTX Glider Macaw Wings
GliderSkin MTX Glider Moth Wings
GliderSkin MTX Glider Mursaat Wings
GliderSkin MTX Glider Necrotic
GliderSkin MTX Glider Personal Gyrocopter
GliderSkin MTX Glider Phoenix
GliderSkin MTX Glider Phoenix Kite
GliderSkin MTX Glider Roaring Dragon Glider
GliderSkin MTX Glider Scaled Dragon Wings
GliderSkin MTX Glider Shattered Cathedral
GliderSkin MTX Glider Shining Blade
GliderSkin MTX Glider Shiverpeaks Hunter
GliderSkin MTX Glider Skeletal Wings
GliderSkin MTX Glider Skyscale Squadron
GliderSkin MTX Glider Snowflake
GliderSkin MTX Glider Soul River
GliderSkin MTX Glider Spectral
GliderSkin MTX Glider Sunspear
GliderSkin MTX Glider Super Adventure
GliderSkin MTX Glider Timekeeper
GliderSkin MTX Glider Whale Spirit
GliderSkin MTX Glider White Feather Wings
GliderSkin MTX Glider White Mantle
@RDotn
Item Mini Aetherblade Admiral
Item Mini Armored Scarlet
Item Mini Caithe
Item Mini First Mate Horrik
Item Mini Helmed Moa Racer
Item Mini Holographic Branded Minotaur
Item Mini Holographic Colossus
Item Mini Holographic Destroyer
Item Mini Holographic Scarlet
Item Mini Mai Trin
Item Mini Molten Berserker
Item Mini Molten Firestorm
Item Mini Reef Rider
Item Mini Toxic Hybrid
Item Mini Toxic Warlock
Item Mini Twisted Horror
Item Mini Twisted Mender
Item Mini Twisted Nightmare
Item Mini Twisted Reaver
Item Mini Twisted Watchwork Moa
@RDvoV
Assassin Transform
Bandit Poisoner Speargun
Bandit Rifleman Speargun
Bandit Saboteur Keg
Bandit Scout Speargun
Bar Brawl
Dredge Suit
Engineer Utility Elixir S
Griffon Air
Griffon Land
Guard Bow
Guard Sword
Mesmer Elite Morph Moa
Mesmer Elite Morph Moa Blue
Mesmer Elite Morph Moa Green
Mesmer Elite Morph Moa Pink
Mesmer Elite Morph Moa White
NPC Bow
NPC Dagger
NPC Hammer
NPC Rifle
NPC Sword
Norn NPC Bear Form
Norn NPC Leopard Form
Norn NPC Raven Form
Norn NPC Wolf Form
Ogre Banner
Player Catapult Test
Transformation Bandit Bomb
Transformation Dredge Mace
Transformation Dredge Rifle
Transformation Dredge Staff
Transformation Dredge Sword
Transformation Jotun Unarmed
Transformation Separatist Bomb
Transformation Skritt Bottle
Transformation Skritt Chain
Transformation Skritt Gear
Zombie Alpha Transform
Zombie Alpha Transform Asura Female
Zombie Alpha Transform Asura Male
Zombie Alpha Transform Charr Female
Zombie Alpha Transform Charr Male
Zombie Alpha Transform Human Female
Zombie Alpha Transform Human Male
Zombie Alpha Transform Norn Female
Zombie Alpha Transform Norn Male
Zombie Alpha Transform Sylvari Female
Zombie Alpha Transform Sylvari Male
@RF/9d
Frostbite
@RI8kf
Skin Ascended Cursed Gloves Heavy
Skin Ascended Cursed Gloves Light
Skin Ascended Cursed Gloves Medium
@RK15P
Cave 02
Cave 03
@RM9c6
Cloth Flap 	2	1-8,10-16
@RO7T4
Dye Exclusive Benevolence
Dye Exclusive Sea Bloom
Dye Exclusive Six-Fold Coral
Dye Exclusive The Deep
Dye Exclusive Tsunami
Dye Exclusive Wisdom
@ROiV2
Mosquito Ambient
Pig Ambient
Player
Raccoon Ambient
Spider Ambient
Vigil's Honor Scepter
@RaMER
InstanceEntry Dark Library
@Rcrlx
Dye Exclusive Afternoon Wine
Dye Exclusive Deep Sea
Dye Exclusive Light Viridian
Dye Exclusive Mustard
Dye Exclusive Pastel Lavender
Dye Exclusive Slate
@RhD5s
Choya Needle Shot
@RoYBJ
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@RphuF
AchievementCategory Bonus Event Boss Rush
MapCinematic Bonus Boss Rush
@RrKZD
Bundle MTX Brawl Cannon Controller
Bundle MTX Brawl Wintersday Mortar
@RrX6G
Infinite
@RuEOC
Demmi Beetlestone Tybalt
Elite Glorious Tybalt
Orrian Armor Tybalt
@RvUEM
Shirt Swimsuit 	2	1-3
Clothing Blacksmith Boots
Clothing Blacksmith Coat
Clothing Blacksmith Gloves
Clothing Blacksmith Leggings
Folded Treasure Map
Treasure Map
@RwYcb
Achievement Weekly Bastion of the Penitent
Achievement Weekly Hall of Chains
Achievement Weekly Key of Ahdashim
Achievement Weekly Mount Balrior
Achievement Weekly Mythwright Gambit
Achievement Weekly Quickplay Raids
Achievement Weekly Raid Encounters
Achievement Weekly Salvation Pass
Achievement Weekly Spirit Vale
Achievement Weekly Stronghold of the Faithful
@Ry8rX
Dye Abyssal Sea
Dye Darkness
Dye Decay
Dye Grave
Dye Risen
Dye Worn Bone
@S/gZN
Buff Thief Heal Signet of Malice
Buff Thief Utility Skale Venom
Thief Heal Signet of Malice
Thief Utility Pitfall
Thief Utility Pitfall Detonate
Thief Utility Seal Area
Thief Utility Seal Area Detonate
Thief Utility Shadow Portal
Thief Utility Shadow Portal Detonate
Thief Utility Shadow Refuge
Thief Utility Signet of Agility
Thief Utility Signet of Shadows
Thief Utility Skale Venom
Thief Utility Thousand Needles
Thief Utility Thousand Needles Detonate
@S5l8j
Gift of Ascension 	2	2-4
Gift of Ascension
@S7ab5
Progress Achievement Desert Oasis Bleached Bones
Progress Achievement Desert Oasis Champion Bounties
Progress Achievement Desert Oasis Legendary Bounties
@S8Ivu
Beetle Cave 	2	1-3
@SBOv6
Chatter Mordremoth
@SEoKj
MONSTER ONLY Harpy Bow
@SFaHK
Endless Doll Tonic
Endless Golem Tonic
Endless Griffon Tonic
@SSomS
Cave 	2	1-3
Cave Ice 01
@ST7kk
Reward Track Alpine Cascades
Reward Track Alpine Crest Blood
Reward Track Alpine Crest Bone
Reward Track Alpine Crest Claw
Reward Track Alpine Crest Fang
Reward Track Alpine Crest Leather
Reward Track Alpine Crest Scale
Reward Track Alpine Crest Totem
Reward Track Alpine Crest Venom
Reward Track Alpine Glacier Blood
Reward Track Alpine Glacier Bone
Reward Track Alpine Glacier Claw
Reward Track Alpine Glacier Fang
Reward Track Alpine Glacier Scale
Reward Track Alpine Glacier Totem
Reward Track Alpine Glacier Venom
Reward Track Alpine Keep
Reward Track Alpine Marches
Reward Track Alpine Powder Blood
Reward Track Alpine Powder Bone
Reward Track Alpine Powder Claw
Reward Track Alpine Powder Fang
Reward Track Alpine Powder Leather
Reward Track Alpine Powder Scale
Reward Track Alpine Powder Totem
Reward Track Alpine Powder Venom
Reward Track Alpine Slope Blood
Reward Track Alpine Slope Bone
Reward Track Alpine Slope Claw
Reward Track Alpine Slope Fang
Reward Track Alpine Slope Leather
Reward Track Alpine Slope Scale
Reward Track Alpine Slope Totem
Reward Track Alpine Slope Venom
Reward Track Alpine Timberland Blood
Reward Track Alpine Timberland Bone
Reward Track Alpine Timberland Claw
Reward Track Alpine Timberland Fang
Reward Track Alpine Timberland Leather
Reward Track Alpine Timberland Scale
Reward Track Alpine Timberland Totem
Reward Track Alpine Timberland Venom
Reward Track Alpine Tundra
Reward Track Arid Sandcastle
Reward Track Desert Archipelago
Reward Track Desert Bluffs
Reward Track Desert Dragonfall
Reward Track Desert Jewel
Reward Track Desert Moon
Reward Track Desert Oasis
Reward Track Desert Palace
Reward Track Desert River
Reward Track Desert Torment
Reward Track Jungle Army
Reward Track Regrown Blood
Reward Track Regrown Brand Blood
Reward Track Regrown Brand Bone
Reward Track Regrown Brand Claw
Reward Track Regrown Brand Fang
Reward Track Regrown Brand Leather
Reward Track Regrown Brand Scale
Reward Track Regrown Brand Totem
Reward Track Regrown Brand Venom
Reward Track Regrown Flame Blood
Reward Track Regrown Flame Bone
Reward Track Regrown Flame Claw
Reward Track Regrown Flame Fang
Reward Track Regrown Flame Scale
Reward Track Regrown Flame Totem
Reward Track Regrown Flame Venom
Reward Track Regrown Gullet Blood
Reward Track Regrown Gullet Bone
Reward Track Regrown Gullet Claw
Reward Track Regrown Gullet Fang
Reward Track Regrown Gullet Leather
Reward Track Regrown Gullet Scale
Reward Track Regrown Gullet Totem
Reward Track Regrown Gullet Venom
Reward Track Regrown Hawke Blood
Reward Track Regrown Hawke Bone
Reward Track Regrown Hawke Claw
Reward Track Regrown Hawke Fang
Reward Track Regrown Hawke Leather
Reward Track Regrown Hawke Scale
Reward Track Regrown Hawke Totem
Reward Track Regrown Hawke Venom
Reward Track Regrown Range Blood
Reward Track Regrown Range Bone
Reward Track Regrown Range Claw
Reward Track Regrown Range Fang
Reward Track Regrown Range Leather
Reward Track Regrown Range Scale
Reward Track Regrown Range Totem
Reward Track Regrown Range Venom
Reward Track Wetland Cape Blood
Reward Track Wetland Cape Bone
Reward Track Wetland Cape Claw
Reward Track Wetland Cape Fang
Reward Track Wetland Cape Scale
Reward Track Wetland Cape Totem
Reward Track Wetland Cape Venom
Reward Track Wetland Glade Blood
Reward Track Wetland Glade Bone
Reward Track Wetland Glade Claw
Reward Track Wetland Glade Fang
Reward Track Wetland Glade Leather
Reward Track Wetland Glade Scale
Reward Track Wetland Glade Totem
Reward Track Wetland Glade Venom
Reward Track Wetland Grotto Blood
Reward Track Wetland Grotto Bone
Reward Track Wetland Grotto Claw
Reward Track Wetland Grotto Fang
Reward Track Wetland Grotto Leather
Reward Track Wetland Grotto Scale
Reward Track Wetland Grotto Totem
Reward Track Wetland Grotto Venom
@SW1Db
Mechanist Bit 	2	2-5
Mechanist Bit Eject
Mechanist Elite
Mechanist Heal
@SXT/2
Rapids Medium 	2	1-4
Waterfall Huge 	2	1-3
Waterfall Large 	2	1-9
Waterfall Medium 	2	1-19
@SYyvR
Cave 01
Cave 02
@SaEHX
Valley Port
@SbUm4
Summoned Creature - Ascalonian Elementalist
Summoned Creature - Ascalonian Monk
Summoned Creature - Ascalonian Warrior
@SgQ1k
SAB World 	2	1-3
SAB Hub
@SiyZt
AchievementCategory WvW Season 	2	1-3
AchievementCategory Aetherpath
AchievementCategory Bosses
AchievementCategory Daily Icebrood Saga
AchievementCategory Daily Living World Season 3
AchievementCategory Daily Living World Season 4
AchievementCategory Fashion
AchievementCategory Historical PvP Achievements
AchievementCategory Rift Hunting
AchievementCategory Shatterer
AchievementCategory Tequatl
AchievementCategory Tutorial
AchievementCategory Weekly Fractals
AchievementCategory WvW
AchievementCategory WvW Collections
AchievementCategory WvW Edge of the Mists
@SjD3g
Marker Nuhoch Wallows
@SkmrI
Jungle Army
Jungle Fleet
Jungle Gold
Jungle Roots
@SmL5E
Dye Acrid
Dye Algae
Dye Caustic
Dye Swampblack
Dye Toxin
@SmQiN
Dye Exclusive Bloody Red
Dye Exclusive Destroyer Orange
Dye Exclusive Incandescent
Dye Exclusive Magma
Dye Exclusive Scorched
Dye Exclusive Sunfire Lava
@Sn9NO
Buff Djinn Charge Interrupted
@Snj54
Desert City
Desert Jewel
@SoMKh
AudioDef
@SpSz+
Bloodcliff Quarry
Bloodsaw Mill
Burrows of Moledavia
Charradis Estate
Dunrock Gulch
Ebonshore Plant
Grendich Ruins
Incendio Templum
Oldgate Clearing
Raintimber Mill
Redreave Mill
Ruins of Oldgate
Stonefall Estate
Village of Butcher's Block
@Sq9dZ
Cave Chains 	2	1-3
Cave 01
@SrstH
Skin Rare Ancient Canthan Heavy Boots
Skin Rare Ancient Canthan Heavy Coat
Skin Rare Ancient Canthan Heavy Gloves
Skin Rare Ancient Canthan Heavy Helm
Skin Rare Ancient Canthan Heavy Leggings
Skin Rare Ancient Canthan Heavy Shoulders
Skin Rare Ancient Canthan Light Boots
Skin Rare Ancient Canthan Light Coat
Skin Rare Ancient Canthan Light Gloves
Skin Rare Ancient Canthan Light Helm
Skin Rare Ancient Canthan Light Leggings
Skin Rare Ancient Canthan Light Shoulders
Skin Rare Ancient Canthan Medium Boots
Skin Rare Ancient Canthan Medium Coat
Skin Rare Ancient Canthan Medium Gloves
Skin Rare Ancient Canthan Medium Helm
Skin Rare Ancient Canthan Medium Leggings
Skin Rare Ancient Canthan Medium Shoulders
@SwBgd
Marker Desert River Augury Teleporter
Marker Desert River Kaidenna
@T6+nD
Proficiency Revenant Axe
Proficiency Revenant Greatsword
Proficiency Revenant Scepter
Proficiency Revenant Shield
@T8/1s
Cave 01
@T9Alp
Mystic Jewel 	3	10,20,30,40,60,100,200
@TAdRt
Item Mini Adolescent Aurene
Item Mini Branded Wyvern
Item Mini Koss
Item Mini Sayida
Item Mini Tar Elemental
Mini Adolescent Aurene
Mini Branded Wyvern
Mini Koss
Mini Sayida
Mini Tar Elemental
@TJkUC
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@TKB1A
Buff Commander Marker 01
Skill Commander Marker 01
Skill Commander Marker Remove 01
@TOlOe
Cave 01
@TQTeH
Guardian
@TRd9u
Event Dolyak Calf
@TRe34
Sand Lion Intelligence
@TSNcL
Dragon - Orrian Rifle
Dragon - Sentinel Mace
Dragon - Sentinel Shield
@TSk44
Quest Charr Tank
@TWm4T
Mini Club Moa Black
Mini Club Moa Blue
Mini Club Moa Green
Mini Club Moa Pink
Mini Club Moa White
@TWtkl
DELETE ME
@TXspr
Effect Glider Forged
Effect Glider Forged Asura
Effect Glider Forged Charr
Effect Glider Forged Norn
GliderSkin MTX Glider Forged
Item MTX Glider Forged
@TYJsI
Recipe Gift of Darkness
Recipe Gift of Light
Recipe Gift of Weather
@TabR2
Transformation Quest Charr Tank
@TeS1u
Tutorial Advanced
@TetW2
MapCinematic Achievement Risen Beachhead
@TfTD0
Location Camera 	2	1-8
@Tg3Jb
MTX Ball Throw
MTX Stick Swing
@TjUWw
NavigationLinkDef 	2	2-4
NavigationNodeDef 	2	2-4
NavigationLinkDef
NavigationNodeDef
@ToFP0
C7 Q5
@TrooP
Super Adventure Box World 	2	1-3
Super Adventure Box Hub
@TvOxs
Alpine Tundra
@TyP6R
Item Mini Inquest Cube Golem
Item Mini Inquest Exterminator Golem
Item Mini Sand Elemental
Mini Inquest Cube Golem
Mini Inquest Exterminator Golem
Mini Sand Elemental
@U+kyw
Campfire 	2	1-4
@U2FY6
Cave 	2	1-4
@U32P2
MONSTER ONLY Karka Unarmed Champion
MONSTER ONLY Karka Unarmed Legendary
MONSTER ONLY Karka Unarmed Ranged
MONSTER ONLY Karka Unarmed Veteran
@U5Xu6
Bundle Event Regrown Ale Mug
Bundle Event Regrown Ascalon Hammer
Bundle Event Regrown Ascalonian Urn
Bundle Event Regrown Ascalonian Wine Bottle
Bundle Event Regrown Cannonball
Bundle Event Regrown Cattle Prod
Bundle Event Regrown Devourer Egg
Bundle Event Regrown Flower
Bundle Event Regrown Ghost Destructor Rifle
Bundle Event Regrown Harpy Pheromones
Bundle Event Regrown Ice Core Collector
Bundle Event Regrown Lashtail Devourer Egg
Bundle Event Regrown Meat On A Stick
Bundle Event Regrown Metal Detector
Bundle Event Regrown Ogre Maul
Bundle Event Regrown Shovel
Bundle Event Regrown Yellow Gentian Flower
Bundle Gullet Ascalon Dagger
Bundle Gullet Ascalon Greatsword
Bundle Gullet Ascalon Hammer
Bundle Gullet Ascalon Mace
Bundle Gullet Ascalon Sword
Bundle Gullet Ascalon Torch
@U6j93
Damage
Deaths
Healing
Kills
Revives
@U71BW
Glacier Ice Prison
@U7SVo
Material Food Salvage Ascended
Material Food Salvage Exotic
Material Food Salvage Fine
Material Food Salvage Rare
@UA8Z9
Proficiency Ranger Dagger
Proficiency Ranger Hammer
Proficiency Ranger Mace
Proficiency Ranger Scepter
Proficiency Ranger Staff
@UCy+B
Cave 01
@UFkgk
Craft Kneel
Downed
Dump
Fish
Hammer
Kneel
MONSTER ONLY Hylek Hammer
Ogre Dump
Ogre Kneel
@UHVdg
PvP Season 28
@UJEXG
Cave 01
Cave 02
Cave Ice 01
@UL1zw
Item Mount Taxi
@ULQ7B
Recipe Hammer Precursor T	1	1-3
Recipe Ooze Terrarium
Trophy Aerated Ooze
Trophy Agonized Ooze
Trophy Blood Ooze
Trophy Blue Ooze
Trophy Corrupted Ooze
Trophy Digested Ooze
Trophy Electrified Ooze
Trophy Flattened Ooze
Trophy Frozen Ooze
Trophy Gravewater Ooze
Trophy Hammer Haft Requisition
Trophy Hammer Head Requisition
Trophy Irradiated Ooze
Trophy Kneel Colossus
Trophy Kneel Fen
Trophy Kneel Gort
Trophy Kneel Mighty Kol
Trophy Kneel Nageling Giant
Trophy Kneel Sand Giant
Trophy Kneel Tomtom
Trophy Poisoned Ooze
Trophy Polarized Ooze
Trophy Ponder Ascalonian
Trophy Ponder Balthazar Temple
Trophy Ponder Boles Deathrain
Trophy Ponder Cobiah
Trophy Ponder Dwayna Temple
Trophy Ponder Ebonhawke Memorial
Trophy Ponder Ferro Butcher
Trophy Ponder Godskull
Trophy Ponder Grenth Temple
Trophy Ponder Jora
Trophy Ponder Kalla Scorchrazor
Trophy Ponder Lyssa Temple
Trophy Ponder Melandru Temple
Trophy Ponder Mighty Oouo
Trophy Ponder Nox Darkheart
Trophy Ponder Ofela Soulcleave
Trophy Ponder Ossan
Trophy Ponder Rurikton
Trophy Ponder Serenity Temple
Trophy Ponder Stonewright
Trophy Ponder Temple Ages
Trophy Ponder Victory Cenotaph
Trophy Ponder Violo Raptorgaze
Trophy Red Ooze
Trophy Singed Ooze
Trophy Toxic Ooze
Trophy Translucent Ooze
Trophy Yellow Ooze
@UM0/1
Torch 	2	1-3
@UW1C2
Mini Pet Jungle Wurm Head
@UYe4r
SAB Choya
SAB Moto
SAB Ooze Blue
SAB Ooze Green
SAB Ooze Yellow
@UZfiZ
Torch 	2	1-3
@Ua3TN
Upgrade Concentration 	2	1-4
@UaoFz
MONSTER ONLY Infinite Molten Braham Mace
MONSTER ONLY Infinite Molten Braham Shield
@UbNCo
Jungle Point 	3	35-39,45-50
@UffDj
Currency Fractal
Currency Guild
Currency Karma
Currency Provisioner Token
Currency PvP League
Currency Transmutation
Currency WvW
Currency WvW Skirmish
@UfmWx
DELETE ME	1	1-11
DELETE ME 12
DELETE ME 13
@UhRgS
Group 	2	1-5
@UiNhh
Cave 	2	1-3
@UiZS5
Cave 01
Cave 02
@Uj7iA
Effect Glider Magic Carpet
Effect Glider Magic Carpet Asura
GliderSkin MTX Glider Magic Carpet
Item MTX Glider Magic Carpet
@UkTBZ
Achievement Desert Torment Lore Book
Achievement Desert Torment Mount Race
@Uom/m
Wood 01
Wood 02
@UpX7g
MONSTER ONLY SAB Ooze Blue
MONSTER ONLY SAB Ooze Green
MONSTER ONLY SAB Ooze Yellow
@UsEWn
Recipe Spear Precursor T	1	1-3
Trophy Plunge Bloody Bill
Trophy Plunge Icy
Trophy Plunge Malchor
Trophy Plunge Mausollus
Trophy Plunge Titan
Trophy Plunge Trinity
Trophy Plunge Verdant
Trophy Plunge Vizier
@UsULk
Mini Pet Avatar of the Tree
Mini Pet Drooburt's Ghost
Mini Pet Pact Airship
Mini Pet Sand Giant
@UvD3D
NavigationLinkDef 	2	2-370,372-397,399-424,427-432,434-446,448-449,451-543,545-571,573,578-582,584-597
NavigationNodeDef 	2	2-302,305-317,319-330,332-369,371-383,387,391-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@UvuA7
Lurk Magic
Lurk Magic Fade
@Uwd5a
Skin Funerary Heavy Boots
Skin Funerary Heavy Coat
Skin Funerary Heavy Gloves
Skin Funerary Heavy Helm
Skin Funerary Heavy Leggings
Skin Funerary Heavy Shoulders
Skin Funerary Light Boots
Skin Funerary Light Coat
Skin Funerary Light Gloves
Skin Funerary Light Helm
Skin Funerary Light Leggings
Skin Funerary Light Shoulders
Skin Funerary Medium Boots
Skin Funerary Medium Coat
Skin Funerary Medium Gloves
Skin Funerary Medium Helm
Skin Funerary Medium Leggings
Skin Funerary Medium Shoulders
Skin Hunter Heavy Boots
Skin Hunter Heavy Coat
Skin Hunter Heavy Gloves
Skin Hunter Heavy Helm
Skin Hunter Heavy Leggings
Skin Hunter Heavy Shoulders
Skin Hunter Light Boots
Skin Hunter Light Coat
Skin Hunter Light Gloves
Skin Hunter Light Helm
Skin Hunter Light Leggings
Skin Hunter Light Shoulders
Skin Hunter Medium Boots
Skin Hunter Medium Coat
Skin Hunter Medium Gloves
Skin Hunter Medium Helm
Skin Hunter Medium Leggings
Skin Hunter Medium Shoulders
Skin Sunspear Basic Heavy Boots
Skin Sunspear Basic Heavy Coat
Skin Sunspear Basic Heavy Gloves
Skin Sunspear Basic Heavy Helm
Skin Sunspear Basic Heavy Leggings
Skin Sunspear Basic Heavy Shoulders
Skin Sunspear Basic Light Boots
Skin Sunspear Basic Light Coat
Skin Sunspear Basic Light Gloves
Skin Sunspear Basic Light Helm
Skin Sunspear Basic Light Leggings
Skin Sunspear Basic Light Shoulders
Skin Sunspear Basic Medium Boots
Skin Sunspear Basic Medium Coat
Skin Sunspear Basic Medium Gloves
Skin Sunspear Basic Medium Helm
Skin Sunspear Basic Medium Leggings
Skin Sunspear Basic Medium Shoulders
Skin Warbeast Heavy Boots
Skin Warbeast Heavy Coat
Skin Warbeast Heavy Gloves
Skin Warbeast Heavy Helm
Skin Warbeast Heavy Leggings
Skin Warbeast Heavy Shoulders
Skin Warbeast Light Boots
Skin Warbeast Light Coat
Skin Warbeast Light Gloves
Skin Warbeast Light Helm
Skin Warbeast Light Leggings
Skin Warbeast Light Shoulders
Skin Warbeast Medium Boots
Skin Warbeast Medium Coat
Skin Warbeast Medium Gloves
Skin Warbeast Medium Helm
Skin Warbeast Medium Leggings
Skin Warbeast Medium Shoulders
@Uwz5X
Recipe Gift of Entertainment
Recipe Gift of History
Recipe Statue Eel
@Uxody
NOT USED 	2	1-15
@V/sPv
Summoned Creature - Wolf
Summoned Dark Imps
Summoned Fire Imps
Summoned Ice Imps
@V5D5A
Sand Shark Bite
@V714N
Progress Achievement C	1	5-8
Progress Achievement C1 Asura
Progress Achievement C1 Human
Progress Achievement C1 Norn
Progress Achievement C1 Sylvari
Progress Achievement C2 Asura
Progress Achievement C2 Human
Progress Achievement C2 Norn
Progress Achievement C2 Sylvari
Progress Achievement C3 Asura
Progress Achievement C3 Human
Progress Achievement C3 Norn
Progress Achievement C3 Sylvari
@VAWEZ
Mount Raptor Mount NPC
@VAikF
Revenant Legendary Renegade Stance
@VGVPN
Marker Raid Lobby
@VGavc
Cave 01
@VIzsS
MONSTER ONLY Hylek Rest 	1	1-6
@VJh+Y
Marker Exalted Portal to Auction Challenge
Marker Exalted Portal to Challenge
Marker Exalted Portal to East Plaza
Marker Exalted Portal to Eastgate
Marker Exalted Portal to Martial Challenge
Marker Exalted Portal to Mushroom Challenge
Marker Exalted Portal to North Plaza
Marker Exalted Portal to Northwatch
Marker Exalted Portal to Racing Challenge
Marker Exalted Portal to South Plaza
Marker Exalted Portal to Southwatch
Marker Exalted Portal to West Plaza
Marker Exalted Portal to Westwatch
@VL7JR
UNUSED
@VM9LJ
PvP Season 06
@VRUjH
Vulture Intelligence
@VSwVk
Skin Back Ash Legion
Skin Back Blood Legion
Skin Back Flame Legion
Skin Back Iron Legion
@VT7u/
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@VWi64
Skin Dungeon Estate Heavy Boots
Skin Dungeon Estate Heavy Coat
Skin Dungeon Estate Heavy Gloves
Skin Dungeon Estate Heavy Helm
Skin Dungeon Estate Heavy Leggings
Skin Dungeon Estate Heavy Shoulders
@VbYKc
Jade Deep P	2	1-7
@VeLhV
Engineer Elite Skills
Engineer Shield
Engineer Turret
Engineer Turret Detonate
@Vg82P
Progress Achievement Desert Palace Champion Bounties
Progress Achievement Desert Palace Legendary Bounties
Progress Achievement Desert Palace Mount Race
@VhoHe
DELETE ME
DELETE ME 02
@VkpIe
Buff Djinn Broken
@Vp/sw
Common Chest
Common Chest Asura
Common Chest Charr
Common Chest Human
Common Chest Norn
Common Chest Sylvari
@VpgEj
Skritt
@Vxjqe
Beckon
Bow
Charge
Cheer
Craft
Dance
Follow
Greet
Laugh
No
Point
Ponder
Sad
Salute
Silly
Surprised
Taunt
Thanks
Threaten
Toast
Upset
Wave
Yes
@Vy301
Birthday Finisher
Finisher Avatar of Death
Finisher Honor Guard
Finisher Martial
Finisher Rank Bear
Finisher Rank Deer
Finisher Rank Dolyak
Finisher Rank Dragon
Finisher Rank Phoenix
Finisher Rank Rabbit
Finisher Rank Shark
Finisher Rank Tiger
Finisher Rank Wolf
Finisher Realm Portal Spike
Finisher WTS Bronze
Finisher WTS Gold
Finisher WTS Silver
@Vym5t
Container Seraph Care Package
@VzRwB
Location Camera 	2	1-11
@Vzf1m
Achievement Bian Tour
Progress Bian Tour
@W1gtI
Shadow Mender Intelligence
Shadow Mender Revive
@W4KNl
Progress Ancient Canthan Boots
Progress Ancient Canthan Coat
Progress Ancient Canthan Gloves
Progress Ancient Canthan Helm
Progress Ancient Canthan Legs
Progress Ancient Canthan Shoulders
@W6HM5
Dye Deep Jade
Dye Energized Jade
Dye Jade Balance
Dye Jade Ink
Dye Verdant Jade
Dye Warm Jadeite
@W8w0W
MapCinematic Achievement Regrown Range
@WAM6K
Skin Stormforged Axe
Skin Stormforged Dagger
Skin Stormforged Focus
Skin Stormforged Greatsword
Skin Stormforged Hammer
Skin Stormforged Mace
Skin Stormforged Pistol
Skin Stormforged Rifle
Skin Stormforged Scepter
Skin Stormforged Shield
Skin Stormforged Staff
Skin Stormforged Sword
Skin Stormforged Torch
Skin Stormforged Warhorn
@WIakd
Sky Vault
@WJlxz
Buff Nuhoch Alchemy
Buff Nuhoch Language
Buff Nuhoch Stealth Detection
@WK7Ug
DEPRECATED 	2	1-3
@WKIuy
Cave 	2	1-10
@WX7Mq
Mini Skyscale Hatchling Reward Chest
@WX97z
Cave 	2	1-10
@Wa5n0
Holosmith Axe
Holosmith Greatsword
Holosmith Hammer
Holosmith Mace
Holosmith Staff
Holosmith Sword
@Waktt
Progress Achievement Desert River Mount Race
@WavWg
Jotun
Molengrad
Owl
Priory
Seraph
@WcECG
Common Bundle Axe
Common Bundle Bone
Common Bundle Branch
Common Bundle Chain
Common Bundle Charrzooka
Common Bundle Club
Common Bundle Coral Shard
Common Bundle Crystal Shard
Common Bundle Egg
Common Bundle Feathers
Common Bundle Gear
Common Bundle Greatsword
Common Bundle Gunk
Common Bundle Hammer
Common Bundle Ice Shard
Common Bundle Lava Rock
Common Bundle Mace
Common Bundle Power Matrix
Common Bundle Rifle
Common Bundle Rock
Common Bundle Rusty Scrap
Common Bundle Scale
Common Bundle Scepter
Common Bundle Seed Pod
Common Bundle Skull
Common Bundle Spider Web
Common Bundle Staff
Common Bundle Tentacle
Common Bundle Tooth
Common Bundle Torch
Common Bundle Tuft of Hair
Common Bundle Venom Sack
Common Bundle Vine
Ogre Maul
Thief Bundle Axe
Thief Bundle Bone
Thief Bundle Branch
Thief Bundle Chain
Thief Bundle Club
Thief Bundle Coral Shard
Thief Bundle Crystal Shard
Thief Bundle Egg
Thief Bundle Essence Sap
Thief Bundle Feathers
Thief Bundle Gear
Thief Bundle Gunk
Thief Bundle Hammer
Thief Bundle Ice Shard
Thief Bundle Lava Rock
Thief Bundle Mace
Thief Bundle Power Matrix
Thief Bundle Rifle
Thief Bundle Rock
Thief Bundle Rusty Scrap
Thief Bundle Scale
Thief Bundle Scepter
Thief Bundle Seed Pod
Thief Bundle Skull
Thief Bundle Staff
Thief Bundle Tentacle
Thief Bundle Tooth
Thief Bundle Torch
Thief Bundle Tuft of Hair
Thief Bundle Venom Sack
Thief Bundle Vine
@WfEyd
Dye Blue Whale
Dye Daybreak
Dye Glossy Black
Dye Midnight Bronze
Dye Rose Gold
Dye Silver Satin
@WhAL8
PvP Free Axe
PvP Free Dagger
PvP Free Focus
PvP Free Greatsword
PvP Free Hammer
PvP Free Longbow
PvP Free Mace
PvP Free Pistol
PvP Free Rifle
PvP Free Scepter
PvP Free Shield
PvP Free Staff
PvP Free Sword
PvP Free Torch
PvP Free Warhorn
@WhDvz
WvW Arrow Cart
WvW Arrow Cart Guild
WvW Ballista
WvW Ballista Guild
WvW Cannon
WvW Catapult
WvW Catapult Guild
WvW Flame Ram
WvW Flame Ram Guild
WvW Guild Siege Golem
WvW Guild Siege Golem Site
WvW Mortar
WvW Siege Golem Blue
WvW Siege Golem Green
WvW Siege Golem Red
WvW Siege Golem Site
WvW Trebuchet
WvW Trebuchet Guild
@WhKBd
GliderSkin MTX Glider Vibrant Wings
Item MTX Glider Vibrant Wings
@WjUF+
Buff Molten Firestorm Phase 	1	2-4
@WnaZx
Recipe Shield Precursor T	1	1-3
Trophy Ascalon City
Trophy Breachmaker
Trophy Colossus
Trophy Demagogue
Trophy Draithor Drill
Trophy Drakin Cinderspire
Trophy Flame Legion Effigy
Trophy Fort Salma
Trophy Frainn
Trophy Frostmaw
Trophy Gargantula
Trophy Gwen Story
Trophy History
Trophy Infinity Coil Commander
Trophy Kendrick Redstaff
Trophy Kilnn Story
Trophy Kilroy Story
Trophy Krait Blood Witch
Trophy Mai Trin
Trophy Molten Alliance
Trophy Ogden Story
Trophy Orr
Trophy Rashenna Story
Trophy Sacrifices
Trophy Saul
Trophy Siegemaster Lormar
Trophy Svanir Shaman
Trophy Taidha Covington
Trophy Tequatl
Trophy Tower
@WnqTM
NavigationLinkDef 	2	2-91
NavigationNodeDef 	2	2-59
NavigationLinkDef
NavigationNodeDef
@X82xs
Guild Armor Crafting Stations
@X9+q1
Buff Signal Source on Remove 	2	1-6
Buff Signal Target on Apply Sourced 	2	1-7
Buff Signal Target on Remove 	2	1-9
Buff Signal Target on Remove Sourced 	2	2-5
Buff Signal Target on Remove
Buff Signal Target on Remove Sourced
Event Dwarven Powder Keg
Event Plug Skritt Tunnel
@XAF7S
Arcane
Cantrip
Conjure
@XAFU3
Desert Moon 	1	0-3
@XCKJF
Cave 01
Cave 03
@XCgfO
Dungeon Garden Nightmare Scepter
Dungeon Garden Nightmare Staff
Dungeon Garden Plant Wolf
@XFQwC
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@XGTt6
Toy Reward Chair Chilly Chaise
@XHRkN
Dye Choya
Dye Desert Harpy
Dye Highlands
Dye Hydra
Dye Iboga
Dye Jacaranda
Dye Mesa
Dye Oasis
Dye Ruin
Dye Sandstorm
Dye Sulfur
@XHchJ
Cave 01
Cave 02
@XHyz0
Ravager Utility 	2	1-4
@XJGFl
Archer Utility 	2	1-4
Archer Elite
Archer Heal
@XNff0
AudioDef 05
@XPQVL
UNUSED
@XRIUk
Dye Exclusive Choya
Dye Exclusive Desert Harpy
Dye Exclusive Hydra
Dye Exclusive Iboga
Dye Exclusive Jacaranda
@XVPu5
Exalted Caster
@XXt30
Reward Track Revenant Corruption
Reward Track Revenant Devastation
Reward Track Revenant Elite Herald
Reward Track Revenant Elite Renegade
Reward Track Revenant Invocation
Reward Track Revenant Retribution
Reward Track Revenant Salvation
@XbMyn
MONSTER ONLY Arid Devourer Unarmed
MONSTER ONLY Arid Parasite Devourer Unarmed
@XeW3r
DELETE ME 	2	3-18
@XoAij
Skin Order Vigil Heavy Boots
Skin Order Vigil Heavy Coat
Skin Order Vigil Heavy Gloves
Skin Order Vigil Heavy Helm
Skin Order Vigil Heavy Leggings
Skin Order Vigil Heavy Shoulders
Skin Order Vigil Light Boots
Skin Order Vigil Light Coat
Skin Order Vigil Light Gloves
Skin Order Vigil Light Helm
Skin Order Vigil Light Leggings
Skin Order Vigil Light Shoulders
Skin Order Vigil Medium Boots
Skin Order Vigil Medium Coat
Skin Order Vigil Medium Gloves
Skin Order Vigil Medium Helm
Skin Order Vigil Medium Leggings
Skin Order Vigil Medium Shoulders
@Xs9Sf
Mini Pet Belinda
@Xtq5e
Cave 01
@Xvnky
Buff QA Machine Gun
Dolyak Swiftness
Paintball Basic Attack
Paintball Reload
Paintball Unload
QA Banana Peel
QA Henchmen Destroy
QA Henchmen Downed
QA Henchmen Elementalist Choose
QA Henchmen Necromancer Choose
QA Henchmen Thief Choose
QA Kamehameha
QA Machine Gun
@Xw/1f
Camera 	2	1-9
Location Camera 	2	1-9
@XwAW2
Bundle Brand Ascalonian Dagger
Bundle Brand Ascalonian Hammer
Bundle Brand Ascalonian Mace
Bundle Brand Ascalonian Sword
Bundle Brand Ascalonian Torch
Bundle Brand Crystal Shard
Bundle Brand Extractor
Bundle Common Ancient Ascalonian Tome
Bundle Common Ancient Orrian Tome
Bundle Common Ash Legion War Banner
Bundle Common Blood Legion War Banner
Bundle Common Charrzooka
Bundle Common Iron Legion War Banner
Bundle Common Ogre Food Pot
Bundle Common Ogre Pet Horn
Bundle Common Order of Whispers Spy Kit
Bundle Common Power Matrix
Bundle Common Vigil War Banner
@XyBxL
Summoned Husk
@Y/f+1
Mini Exalted Caster
Mini Nuhoch Hammer
@Y1xWP
Branded Devourer Tail Swipe
Corrupted Norn Sword Slash
Fire Imp Fire Blast
Ooze Blue Rapid Fire
Ooze Yellow Arcane Shield
Ooze Yellow Glue Shot
Undead Chicken Kick
Undead Drake Chomp
Undead Drake Tail Spin
Undead Giant Stomp
Undead Giant Throw Grubs
Undead Hammer Banish
Undead Harpoon Flurry
Undead Harpy Churning Earth
Undead Krait Javelin Crippling Throw
Undead Krait Javelin Weakening Throw
Undead Shield Bash
Undead Spectral Hammer Attack
Undead Spider Egg Sac
Undead Spider Web Pull
Undead Wraith Teleport
@Y2dbn
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@Y2sM/
Skin Strelitzia Crystallinum Axe
Skin Strelitzia Crystallinum Dagger
Skin Strelitzia Crystallinum Focus
Skin Strelitzia Crystallinum Greatsword
Skin Strelitzia Crystallinum Hammer
Skin Strelitzia Crystallinum Mace
Skin Strelitzia Crystallinum Pistol
Skin Strelitzia Crystallinum Rifle
Skin Strelitzia Crystallinum Scepter
Skin Strelitzia Crystallinum Shield
Skin Strelitzia Crystallinum Spear
Skin Strelitzia Crystallinum Staff
Skin Strelitzia Crystallinum Sword
Skin Strelitzia Crystallinum Torch
Skin Strelitzia Crystallinum Warhorn
@Y42U6
MapCinematic Achievement Valley Coast
@Y5pxf
Omega Elementalist
Omega Engineer
Omega Guardian
Omega Mesmer
Omega Necromancer
Omega Ranger
Omega Revenant
Omega Thief
Omega Warrior
@Y6dwg
Activate Mastery Skill 	2	1-6
Activate Mastery Skill
@YCO8p
Choya Blue
Choya Blue Ambient
Choya Green
Choya Green Ambient
Choya Intelligence
Choya Red
Choya Red Ambient
Lurk Choya
Unlurk Choya
@YCSkJ
C3 Q1 Asura
@YF3bZ
AudioDef
@YFnM+
Mini Desert Agent Kito
Mini Desert Archon Iberu
Mini Desert Ayoub
Mini Desert Dunkoro
Mini Desert Primeval Dahlah
Mini Desert Primeval Nadijeh
Mini Desert Primeval Nahlah
Mini Desert Primeval Wasi
Mini Desert Zalambur
@YH1hg
Dye Benevolence
Dye Sea Bloom
Dye Six-Fold Coral
Dye The Deep
Dye Tsunami
Dye Wisdom
@YH4hY
Item MTX Glider Citadel Assault
@YHeGh
Test Champion Ambient
Test Champion Animal
Test Champion Asura
Test Champion Bandit
Test Champion Basilisk
Test Champion Batwing
Test Champion Bear
Test Champion Bird
Test Champion Boar
Test Champion Cat
Test Champion Centaur
Test Champion Charr
Test Champion Charr Renegade
Test Champion Crustacean
Test Champion Crystal Dragon
Test Champion Devourer
Test Champion Dog
Test Champion Dog Plant
Test Champion Dog Warg
Test Champion Drake
Test Champion Dredge
Test Champion Dwarf
Test Champion Elemental
Test Champion Ettin
Test Champion Fire Dragon
Test Champion Fish
Test Champion Flame Legion
Test Champion Fleshreaver
Test Champion Giant
Test Champion Golem
Test Champion Grawl
Test Champion Griffon
Test Champion Guard
Test Champion Halloween
Test Champion Harpy
Test Champion Human
Test Champion Ice Dragon
Test Champion Imp
Test Champion Inquest
Test Champion Insect
Test Champion Jotun
Test Champion Kodan
Test Champion Krait
Test Champion Largos
Test Champion Machine
Test Champion Minotaur
Test Champion Nightmare Court
Test Champion Nightmare Court Duelist
Test Champion Nightmare Court Pet
Test Champion None
Test Champion Norn
Test Champion Ogre
Test Champion Ogre Pet
Test Champion Ooze
Test Champion PVP Blue
Test Champion PVP Green
Test Champion PVP Red
Test Champion Pirate
Test Champion Pirate Pet
Test Champion Pirate Steam
Test Champion Plant
Test Champion Player
Test Champion Quaggan
Test Champion Raptor
Test Champion Reptile
Test Champion Rodent
Test Champion Ruminant
Test Champion Skale
Test Champion Skelk
Test Champion Skritt
Test Champion Sons of Svanir
Test Champion Spider
Test Champion Steam
Test Champion Steam Pirate
Test Champion Sylvari
Test Champion Tengu
Test Champion Test Dummy
Test Champion Troll
Test Champion Undead Dragon
Test Champion Underworld
Test Champion Windrider
Test Champion Worm
@YHu2D
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@YJuYZ
Item Dragon Bash Heavy Boots
Item Dragon Bash Heavy Gloves
Item Dragon Bash Light Boots
Item Dragon Bash Light Gloves
Item Dragon Bash Medium Boots
Item Dragon Bash Medium Gloves
Mini Pet Dragon Bash Blue Orb
Mini Pet Dragon Bash Dog Husky
Mini Pet Dragon Bash Dog Papillon
Mini Pet Dragon Bash Duckling
Mini Pet Dragon Bash Jhavi
Mini Pet Dragon Bash Sheep
Skin Dragon Bash Sacred Raven Axe
Skin Dragon Bash Sacred Raven Dagger
Skin Dragon Bash Sacred Raven Focus
Skin Dragon Bash Sacred Raven Greatsword
Skin Dragon Bash Sacred Raven Hammer
Skin Dragon Bash Sacred Raven Longbow
Skin Dragon Bash Sacred Raven Mace
Skin Dragon Bash Sacred Raven Pistol
Skin Dragon Bash Sacred Raven Rifle
Skin Dragon Bash Sacred Raven Scepter
Skin Dragon Bash Sacred Raven Shield
Skin Dragon Bash Sacred Raven Spear
Skin Dragon Bash Sacred Raven Staff
Skin Dragon Bash Sacred Raven Sword
Skin Dragon Bash Sacred Raven Torch
Skin Dragon Bash Sacred Raven Warhorn
@YLtpe
Janin Journal 	1	1-4
Aetherblade Journal Entry
@YNFeu
Progress Reward Track Alpine
Progress Reward Track Catacombs
Progress Reward Track Desert
Progress Reward Track Dragon
Progress Reward Track Jungle
Progress Reward Track Jungle Bear
Progress Reward Track Jungle Deer
Progress Reward Track Jungle Dolyak
Progress Reward Track Jungle Dragon
Progress Reward Track Jungle Phoenix
Progress Reward Track Jungle Rabbit
Progress Reward Track Jungle Shark
Progress Reward Track Jungle Tiger
Progress Reward Track Jungle Wolf
Progress Reward Track Legacy Armor
Progress Reward Track Regrown
Progress Reward Track Shaman
Progress Reward Track Wetland
@YTnxd
Recipe Gift of Metal
@YUvVA
Transform Alpine Slope Griffon Air
Transform Alpine Slope Rock
@YVm40
NavigationLinkDef 	2	2-566
NavigationNodeDef 	2	2-405,407
NavigationLinkDef
NavigationNodeDef
@YauYO
NavigationLinkDef 	2	2-38,40-62
NavigationNodeDef 	2	2-46
NavigationLinkDef
NavigationNodeDef
@YazPA
Deadshot
@YbJZr
Siege Might 	2	1-10
@Ycw9A
Campfire 	2	1-4
@YfzNg
PvP Season 04
@Yg+mG
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@YisNW
Waterfall 	2	1-6
@YkT/T
Statue Shield
@Ykk3P
Skin Glimmering Resin Axe
Skin Glimmering Resin Dagger
Skin Glimmering Resin Focus
Skin Glimmering Resin Greatsword
Skin Glimmering Resin Hammer
Skin Glimmering Resin Mace
Skin Glimmering Resin Pistol
Skin Glimmering Resin Rifle
Skin Glimmering Resin Scepter
Skin Glimmering Resin Shield
Skin Glimmering Resin Spear
Skin Glimmering Resin Staff
Skin Glimmering Resin Sword
Skin Glimmering Resin Torch
Skin Glimmering Resin Warhorn
@YojdT
Anchor
Moshpoipoi
Orsippus
@YpHZU
Quest Charr Tank
@YsDb8
Clockwork Nightmare
Clockwork Skelk
Clockwork Skelk Veteran
Mordrem Maggot
Mordrem Troll Insect Swarm
Ogre Pet Bat
Ogre Pet Devourer
Ogre Pet Drake Salamander
Ogre Pet Moa Red
Ogre Pet Raptor
Ogre Pet Rock Dog
Summoned Branded Devourer
Summoned Charr Car
Summoned Creature Chicken
Summoned Ice Drake Hatchling
Summoned Ice Elemental
Summoned Shadow Fiend
Undead Chicken
Undead Drake Hatchling
Undead Grub
Undead Hylek
Undead Maggot
@YwwN0
Fractals
@YxM24
Buff Aspect Crystal 	2	1-6
@Z/YTt
Cave 01
@Z5vMW
Item Mini Chromatic Choya
Item Mini Heket
Mini Chromatic Choya
Mini Heket
@Z9I2P
ControlPanel	2	1-4
Tar 	2	2-108
Torch 	2	1-3
Tar
@ZBGFS
C1 Q1 Norn
@ZEd1l
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@ZItoD
Recipe Pistol Precursor T	1	1-3
Recipe Confetti Pouch
Recipe Trickster Cream Pie
Trophy Chaotic Trickery
Trophy Clear Chamber
Trophy Clear Stage
Trophy Clear Temple
Trophy Colored Paper
Trophy Godly Trickery
Trophy Holy Trickery
Trophy Mystic Soup
Trophy Prank Amber Wurm
Trophy Prank Arcane Council
Trophy Prank Claw Jormag
Trophy Prank Cobalt Wurm
Trophy Prank Crimson Wurm
Trophy Prank Drakin Cinderspire
Trophy Prank Evon Gnashblade
Trophy Prank Jade Maw
Trophy Prank Karka Queen
Trophy Prank Kiel
Trophy Prank Knut
Trophy Prank Lawson Marriner
Trophy Prank Old Tom
Trophy Prank Otyugh
Trophy Prank Pale Tree
Trophy Prank Queen Jennah
Trophy Prank Risen Giant
Trophy Prank Sand Giant
Trophy Prank Skritt King
Trophy Prank Smodur
Trophy Prank Tequatl
Trophy Prank Voice Koda
Trophy Skritt Trickery
Trophy Soil Cleansed
Trophy Trickery Ilya
Trophy Trickery Lyss
Trophy Trickery Lyssa
@ZKXkG
PvP Season 44
@ZLmW0
Bounty Hunter
@ZR7LI
Fireworks 1
QA 1 Wolf
QA 2 Wolf
QA 3 Wolf
QA Aegis
QA Condition Blind
QA Condition Chill
QA Condition Cripple
QA Condition Daze
QA Condition Fear
QA Condition Freeze
QA Condition Immobilize
QA Condition Knockback
QA Condition Knockdown
QA Condition Launch
QA Condition Return
QA Condition Stun
QA Condition Weakness
QA Cripple
QA Flying Cow
QA Fury
QA Health 1
QA Immobilize
QA Jelly Poison
QA Jelly Slap
QA Jelly Whirlpool
QA Might 1
QA Poison
QA Protection 1
QA Regen 1
QA Self Launch
QA Shark Bite
QA Shark Blast
QA Shark Spit
QA Swiftness
Test Choking Death
Test Electric Death
Test Fire Death
Test Ice Death
Test Physical Death
@ZXU+U
Buff Common Knockdown
@Zczpn
Jade Bot Charging Station
@Zeayn
Hint Jade Bot Personal Waypoint
Hint Jade Bot Power Core
Hint Jade Bot Workbench
@ZgwkY
Event Norn NPC Bear Form
Event Norn NPC Leopard Form
Event Norn NPC Raven Form
Event Norn NPC Wolf Form
@Zk6B7
Skin Monument Axe
Skin Monument Dagger
Skin Monument Focus
Skin Monument Greatsword
Skin Monument Hammer
Skin Monument Longbow
Skin Monument Mace
Skin Monument Pistol
Skin Monument Rifle
Skin Monument Scepter
Skin Monument Shield
Skin Monument Shortbow
Skin Monument Spear
Skin Monument Staff
Skin Monument Sword
Skin Monument Torch
Skin Monument Warhorn
@ZkeiX
GliderSkin MTX Glider Shattered Bloodstone
Item MTX Glider Shattered Bloodstone
@ZnY31
Condition Confusion
Condition Fear
Retaliation
@Znfvn
Legendary Expansion 3 Axe Precursor
Legendary Expansion 3 Dagger Precursor
Legendary Expansion 3 Focus Precursor
Legendary Expansion 3 Hammer Precursor
Legendary Expansion 3 Mace Precursor
Legendary Expansion 3 Pistol Precursor
Legendary Expansion 3 Rifle Precursor
Legendary Expansion 3 Scepter Precursor
Legendary Expansion 3 Shield Precursor
Legendary Expansion 3 Staff Precursor
Legendary Expansion 3 Sword Precursor
Legendary Expansion 3 Torch Precursor
Legendary Expansion 3 Warhorn Precursor
Skin Legendary Expansion 3 Axe Precursor
Skin Legendary Expansion 3 Dagger Precursor
Skin Legendary Expansion 3 Focus Precursor
Skin Legendary Expansion 3 Hammer Precursor
Skin Legendary Expansion 3 Mace Precursor
Skin Legendary Expansion 3 Pistol Precursor
Skin Legendary Expansion 3 Rifle Precursor
Skin Legendary Expansion 3 Scepter Precursor
Skin Legendary Expansion 3 Shield Precursor
Skin Legendary Expansion 3 Staff Precursor
Skin Legendary Expansion 3 Sword Precursor
Skin Legendary Expansion 3 Torch Precursor
Skin Legendary Expansion 3 Warhorn Precursor
@ZqbsA
Buff Guild WvW Fort Healing
Buff Guild WvW Fort Health
Buff Guild WvW Fort Karma
Buff Guild WvW Fort Magic Find
Buff Guild WvW Fort Power
Buff Guild WvW Fort Precision
Buff Guild WvW Fort Supply
Buff Guild WvW Fort Swiftness
Buff Guild WvW Fort Toughness
Buff Guild WvW Fort Vitality
@ZzC9K
Torch 	2	1-21,23-31
@a+kCB
Cave 01
Cave 02
Cave Ice 01
@a7X++
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@a8ZDw
AudioDef
AudioDef 02
@aEr5v
Item MTX Glider Watchwork
@aFt/f
Toy Bloodstone Ascender
Toy Broom
Toy Mad Mirror
Toy Magic Carpet
@aIVt5
Axe
Dagger
Focus
Greatsword
Hammer
Harpoon
Mace
Pistol
Rifle
Scepter
Shield
Speargun
Staff
Sword
Torch
Trident
Warhorn
@aIlVd
Bundle Jotun Axe
Bundle Jotun Shield
Bundle Jotun Sword
Cinematic Test Bow
Cinematic Test Staff
@aPdKD
Progress Frode's Journal
@aSWLD
Achievement Desert River Forgotten Debris
Achievement Desert River Lore Book
Achievement Desert River Mount Race
@aTnnk
Dragon Bash Jorbreaker
Dragon Bash Zhaitaffy
@acQ2z
Chatter Citizen 	2	1-4
Chatter Aetherblade Charr
Chatter Aetherblade Human
Chatter Aetherblade Norn
@aigiY
Cave 01
Cave 02
@aoOGv
Cave 02
Cave 03
Cave Ice 01
@apOCV
TEST WvW Dagger
TEST WvW Focus
TEST WvW Hammer
TEST WvW Longbow
TEST WvW Mace
TEST WvW Pistol
TEST WvW Rifle
TEST WvW Scepter
TEST WvW Shield
TEST WvW Staff
TEST WvW Sword
TEST WvW Warhorn
WvW Arrow Cart Blueprint Bundle
WvW Arrow Cart Controller
WvW Ballista Blueprint Bundle
WvW Ballista Controller
WvW Cannon Blueprint Bundle
WvW Cannon Controller
WvW Catapult Blueprint Bundle
WvW Catapult Controller
WvW Flame Ram Blueprint Bundle
WvW Flame Ram Controller
WvW Mortar Controller
WvW Shield Generator Blueprint Bundle
WvW Shield Generator Controller
WvW Trebuchet Blueprint Bundle
WvW Trebuchet Controller
WvW Turret Door Bundle
@asrYm
MapCinematic Guild Content Event Alpine Timberland
MapCinematic Guild Content Event Regrown Brand
MapCinematic Guild Content Event Regrown Gullet
MapCinematic Guild Content Event Regrown Hawke
MapCinematic Guild Content Event Valley Lost
MapCinematic Guild Content Event Wetland Cape
@axXpL
Cave 01
@azIDe
Location Camera 	2	1-11
@b0DG6
PvP Season 36
@b1ge6
Structure Stone 	2	1-3,8-16
@b2hEp
Progress Adventure Template
@b4jEj
Bundle Event Wetland Cape Mortar Seed
@b4wZs
MapCinematic Achievement Risen Shore
@b596h
AudioDef
@b62nh
Unused Skill 	2	1-7
@b938W
Cave Ice
Cave Machine
@bCkqp
MONSTER ONLY Braham Mace
MONSTER ONLY Braham Shield
@bEw7/
Location Camera 	2	1-9
@bHz2S
MapCinematic Guild Content Puzzle Alpine Powder
MapCinematic Guild Content Puzzle Regrown Ashford
MapCinematic Guild Content Puzzle Wetland Grotto
@bIHQz
Warrior Arms
Warrior Defense
Warrior Discipline
Warrior Paragon
Warrior Spellbreaker
Warrior Strength
Warrior Tactics
@bMAUA
Cave 01
@bOxDp
SAB Ooze Blue
SAB Ooze Green
SAB Ooze Yellow
@bUkPP
Bear
Bunny
Crossroads
Dolyak Pass
Homestead
Raven
Snow Leopard
Svanir's Dome
Wolf
@bWe3B
Skin Bleeding Edge Inquest Axe
Skin Bleeding Edge Inquest Dagger
Skin Bleeding Edge Inquest Focus
Skin Bleeding Edge Inquest Greatsword
Skin Bleeding Edge Inquest Hammer
Skin Bleeding Edge Inquest Harpoon
Skin Bleeding Edge Inquest Mace
Skin Bleeding Edge Inquest Pistol
Skin Bleeding Edge Inquest Rifle
Skin Bleeding Edge Inquest Scepter
Skin Bleeding Edge Inquest Shield
Skin Bleeding Edge Inquest Staff
Skin Bleeding Edge Inquest Sword
Skin Bleeding Edge Inquest Torch
Skin Bleeding Edge Inquest Warhorn
@bWt0W
PvP Season 13
@ba5T7
Buff Coast Oasis Brown
Buff Coast Oasis Bug
Buff Coast Oasis Coral
Buff Coast Oasis Feather
Buff Coast Oasis Fern
Buff Coast Oasis Frog
Buff Coast Oasis Mushroom
Buff Coast Oasis Stem
Buff Coast Puzzle A
Buff Coast Puzzle B
Buff Coast Puzzle C
Buff Crab Held
Skill Coast Oasis Brown
Skill Coast Oasis Bug
Skill Coast Oasis Complete
Skill Coast Oasis Coral
Skill Coast Oasis Feather
Skill Coast Oasis Fern
Skill Coast Oasis Frog
Skill Coast Oasis Mushroom
Skill Coast Oasis Stem
@bcGDI
Cave 01
Cave 02
@bfWO1
Soulbeast Pet Bee
Soulbeast Pet Bristleback Bristleback
Soulbeast Pet Devourer Carrion
Soulbeast Pet Devourer Lashtail
Soulbeast Pet Devourer Whiptail
Soulbeast Pet Drake Ice
Soulbeast Pet Drake Marsh
Soulbeast Pet Drake Reef
Soulbeast Pet Drake River
Soulbeast Pet Drake Salamander
Soulbeast Pet Jellyfish Red
Soulbeast Pet Moa Black
Soulbeast Pet Moa Blue
Soulbeast Pet Moa Pink
Soulbeast Pet Moa Red
Soulbeast Pet Moa White
Soulbeast Pet Otter
Soulbeast Pet Pig Boar
Soulbeast Pet Pig Pig
Soulbeast Pet Pig Siamoth
Soulbeast Pet Pig Wallow
Soulbeast Pet Pig Warthog
Soulbeast Pet Raptor Swiftwing
Soulbeast Pet Shark Shark
Soulbeast Pet Siege Turtle
Soulbeast Pet Spider Black Widow
Soulbeast Pet Spider Cave
Soulbeast Pet Spider Forest
Soulbeast Pet Spider Jungle
Soulbeast Pet Vampire Bat
Soulbeast Pet Warclaw
Soulbeast Pet Wyvern Electric
Soulbeast Pet Wyvern Fire
@bfXqe
Bundle Desert Oasis Barrel
@bgSOp
PvP Season 21
@bj8He
Karma Ogre Pet Devourer
Karma Ogre Pet Drake Salamander
Karma Ogre Pet Moa Red
Karma Ogre Pet Raptor
Karma Ogre Pet Rock Dog
@bjGv7
Buff Primordial Stance
Buff Stone Resonance
@bsBAW
Torch 	2	1-21,23-31
@bvGYh
Bloomhunger Spit 	2	1-4
@byJOF
Torch Sconce 	2	1-27
Torch Small 	2	1-8
Torch 01
@c5iW8
PvP Season 31
@c7cpW
Cave 01
Cave 02
@c7mKr
Recipe Mace Precursor T	1	1-3
Recipe Indigo Mushroom Milkshake
Recipe Mashed Purple Potatoes
Recipe Mushrooms Yakkington
Recipe Sea Urchin Roe Sushi
Recipe Undersea Wurm Sushi
Trophy Dance for Abaddon
Trophy Dance for Balthazar
Trophy Dance for Dwayna
Trophy Dance for Grenth
Trophy Dance for Lyssa
Trophy Dance for Melandru
Trophy Dance for Queen Jennah
Trophy Dance for Skritt King
@c7nZF
Mini Pet Caithe
Mini Pet Charr Assassin
Mini Pet Ghost Carlotta
Mini Pet Quaggan Ghost
@cA8/D
Skin Four Winds Leviathan Bone Axe
Skin Four Winds Leviathan Bone Dagger
Skin Four Winds Leviathan Bone Focus
Skin Four Winds Leviathan Bone Greatsword
Skin Four Winds Leviathan Bone Hammer
Skin Four Winds Leviathan Bone Longbow
Skin Four Winds Leviathan Bone Mace
Skin Four Winds Leviathan Bone Pistol
Skin Four Winds Leviathan Bone Rifle
Skin Four Winds Leviathan Bone Scepter
Skin Four Winds Leviathan Bone Shield
Skin Four Winds Leviathan Bone Spear
Skin Four Winds Leviathan Bone Staff
Skin Four Winds Leviathan Bone Sword
Skin Four Winds Leviathan Bone Torch
Skin Four Winds Leviathan Bone Warhorn
Skin Four Winds Zephyrite Axe
Skin Four Winds Zephyrite Dagger
Skin Four Winds Zephyrite Focus
Skin Four Winds Zephyrite Greatsword
Skin Four Winds Zephyrite Hammer
Skin Four Winds Zephyrite Longbow
Skin Four Winds Zephyrite Mace
Skin Four Winds Zephyrite Pistol
Skin Four Winds Zephyrite Rifle
Skin Four Winds Zephyrite Scepter
Skin Four Winds Zephyrite Shield
Skin Four Winds Zephyrite Staff
Skin Four Winds Zephyrite Sword
Skin Four Winds Zephyrite Torch
Skin Four Winds Zephyrite Warhorn
@cEZ4o
InstanceEntry Regrown Hatchery
@cFT5n
Norn Bear
Windmill King
@cMnwg
Location Boss East
Location Boss North
Location Boss South
Location Boss West
@cMrQc
Recipe Longbow Precursor T	1	1-3
Trophy Black Crocus
Trophy Blooming Artichoke
Trophy Crimson Sunflower
Trophy Foxglove
Trophy Germinate Blackberries
Trophy Germinate Butternut Squash
Trophy Germinate Cabbage
Trophy Germinate Carrots
Trophy Germinate Chili Peppers
Trophy Germinate Ghost Pepper
Trophy Germinate Omnomberries
Trophy Germinate Pumpkins
Trophy Germinate Raspberries
Trophy Germinate Spinach
Trophy Germinate Strawberry
Trophy Germinate Zucchini
Trophy Longbow Stave Requisition
Trophy Longbow String Requisition
Trophy Lotus Flower
Trophy Lovely Dandelion
Trophy Terebinth Flower
Trophy Vinewrath Blossom
@cNuh6
Lurk Mordrem Troll
Lurk Vinetooth
Unlurk Jungle Vinetooth
Unlurk Mordrem Troll
Vampire Beast Lurk
Vampire Beast Unlurk
@cTaHM
Mail Herald Asura
Mail Herald Charr
Mail Herald Human
Mail Herald Norn
Mail Herald Sylvari
@cV4/M
GliderSkin MTX Glider Shattered Stone Wings
Item MTX Glider Shattered Stone Wings
@cW5Jm
Sky Rise 	1	0-3
@cXajt
Common
@cbh9H
Ultimate Dominator 	2	2-10
Combat Healer
Dances with Demons
Defier of Doubt
Dungeon Master
Emperor
Gold Fractal Master
Golden
Great Jungle Wurm Slayer
Leaves No Hero Behind
Master Crafter
Nightmare Aspect
PvP Capricorn
PvP Coliseum
PvP Skyhammer
PvP Spirit Watch
PvP True Dragon
Sanctum Sprinter
Tequatl Slayer
The Archdesigner
The Unclean
@cj4UN
AchievementCategory Bonus Event Sunken Treasure Week
@cjvfw
Campfire 	2	1-4
@ckOWk
Buff Braham Wolf Form
Item Braham Wolf Form
Transform Braham Wolf Form
@cmZFv
AchievementCategory SAB World 	2	1-3
@cvwAF
Location Camera 	2	1-5
@cwnMP
Skin Bundle - Recharger
Skin Bundle Common Ash Legion War Banner
Skin Bundle Common Blood Legion War Banner
Skin Bundle Common Iron Legion War Banner
Skin Bundle Common Shovel
Skin Bundle Common Vigil War Banner
Skin Bundle Dungeon Furnace Dredge Ore
Skin Bundle Dungeon Furnace Glowing Rock
Skin Bundle Dwarven Powder Keg
Skin Bundle Engineer Bomb Kit
Skin Bundle Engineer Grenade Kit
Skin Bundle Engineer Med Kit
Skin Bundle Engineer Mortar Kit
Skin Bundle Event Alpine Big Tasty Fish
Skin Bundle Event Alpine Boulder
Skin Bundle Event Alpine Captured Skritt
Skin Bundle Event Alpine Dolyak Treat Bag
Skin Bundle Event Alpine Durmand Priory Tablet
Skin Bundle Event Alpine Lily Flower
Skin Bundle Event Alpine Pungent Gladiolus Flower
Skin Bundle Event Alpine Rabbit Held
Skin Bundle Event Alpine Stalagmite
Skin Bundle Event Regrown Ascalonian Urn
Skin Bundle Event Regrown Cannonball
Skin Bundle Event Regrown Harpy Pheromones
Skin Bundle Event Regrown Ice Core Collector
Skin Bundle Event Regrown Ogre Maul
Skin Bundle Event Regrown Range Flamethrower
Skin Bundle Event Valley Forest Flower
Skin Bundle Event Valley Old Wine Bottle
Skin Bundle Event Valley Troll Runestone
Skin Bundle Event Wetland Blopp Countermeasure
Skin Bundle Event Wetland Corrupted Stump
Skin Bundle Event Wetland Golem Energy Core
Skin Bundle Event Wetland Golem Part Arm
Skin Bundle Event Wetland Golem Part Body
Skin Bundle Event Wetland Golem Part Leg
Skin Bundle Event Wetland Inquest Golem Arm
Skin Bundle Event Wetland Inquest Golem Body
Skin Bundle Event Wetland Inquest Golem Head
Skin Bundle Event Wetland Inquest Golem Leg
Skin Bundle Event Wetland Sylvari Turret Seed
Skin Bundle Thief Rock
@d10qM
PvP Season 45
@d1GuW
Cave 01
@d1ynH
DELETE ME
@d3Mc8
Water Djinn Ice Spear
@d9PzK
Torch Sconce 	2	1-27
Torch Small 	2	1-8
Torch 01
@dAXbB
Cave 	2	1-4
@dDmdG
Effect Glider Zephyrite Paraglider
Effect Glider Zephyrite Paraglider Asura
Effect Glider Zephyrite Paraglider Charr
Effect Glider Zephyrite Paraglider Norn
GliderSkin MTX Glider Zephyrite Paraglider
@dJfCV
Exalted Tarnished Traitor
@dMVlV
Dye Exclusive Abyssal Forest
Dye Exclusive Arid
Dye Exclusive Auric
Dye Exclusive Bloom
Dye Exclusive Jungle
Dye Exclusive Nightmare
@dTeIZ
Toy Bass Guitar
Toy Flute
Toy Harp
Toy Lute
@dYKs0
Mini Pet Arctic Fox Kit
Mini Pet Dolyak Calf
Mini Pet Fawn
Mini Pet Puppy
@dZ+m/
Buff Water Djinn Water Armor
Water Djinn Water Armor
@dcxqS
MapCinematic Achievement Regrown Brand Shatterer
MapCinematic Achievement Wetland Bayou Jungle Wurm
MapCinematic Achievement Wetland Riverside Fire Elemental
@ddLeq
Recipe Gift of Nature
Recipe Gift of Stealth
Recipe Statue Wolf
@dfQTp
Skin Exotic Kurzick Axe
Skin Exotic Kurzick Dagger
Skin Exotic Kurzick Focus
Skin Exotic Kurzick Greatsword
Skin Exotic Kurzick Hammer
Skin Exotic Kurzick Mace
Skin Exotic Kurzick Pistol
Skin Exotic Kurzick Rifle
Skin Exotic Kurzick Scepter
Skin Exotic Kurzick Shield
Skin Exotic Kurzick Spear
Skin Exotic Kurzick Staff
Skin Exotic Kurzick Sword
Skin Exotic Kurzick Torch
Skin Exotic Kurzick Warhorn
@djIen
Tutorial Crafting
@djvqn
Mini Pet PvP Knight
Mini Pet PvP Tybalt
@djzoZ
Windmill King Throw
Windmill King Whirl
@dkSRp
Marker Halloween Vendor
Marker Halloween Vendor Homestead
Marker Halloween Vendor Weekly
Marker Halloween Weaponsmith
@drwC7
Cave 01
@du6OZ
MapCinematic Achievement Valley Hill
@e+IZI
UNUSED
@e+mSj
Mordrem Maggot Unarmed
@e/BJU
Reward Track Dragon Bash
Reward Track Four Winds
Reward Track Halloween
Reward Track Wintersday
@e/k+W
NavigationLinkDef 	2	2-607
NavigationNodeDef 	2	2-104,106-203,209,211,213-268,270-272,274-293,296-301,304-317,319-330,332-369,371-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@e/zyg
REPLACE ME 	2	2-10
REPLACE ME
@e1Qwe
Guardian Utility Trap 	1	2-4
Mesmer Virtuoso Utility 	2	1-5,7-10
Ranger Archer Utility 	2	1-4
Engineer Elite Elixir X
Engineer Elite Supply Crate
Engineer Mechanist Elite
Engineer Mechanist Heal
Engineer Utility Blast Gyro
Engineer Utility Bomb Kit Bundle
Engineer Utility Bulwark Gyro
Engineer Utility Elixir B
Engineer Utility Elixir C
Engineer Utility Elixir Gun
Engineer Utility Elixir R
Engineer Utility Elixir S
Engineer Utility Elixir U
Engineer Utility Flamethrower
Engineer Utility Personal Battering Ram
Engineer Utility Purge Gyro
Engineer Utility Rocket Boots
Engineer Utility Rocket Turret
Engineer Utility Shredder Gyro
Engineer Utility Slick Shoes
Engineer Utility Turret Net
Engineer Utility Turret Rifle
Engineer Utility Turret Thumper
Engineer Utility Utility Goggles
Guardian Elite Renewed Focus
Guardian Elite Signet of Courage
Guardian Heal Signet of Resolve
Guardian Knight Elite
Guardian Knight Heal
Guardian Utility Bow of Truth
Guardian Utility Hallowed Ground
Guardian Utility Hammer of Wisdom
Guardian Utility Merciful Intervention
Guardian Utility Purging Flames
Guardian Utility Sanctuary
Guardian Utility Save Yourselves
Guardian Utility Signet of Judgment
Guardian Utility Signet of Wrath
Guardian Utility Sword of Justice
Mesmer Elite Morph
Mesmer Utility Arcane Thievery
Mesmer Utility Blink
Mesmer Utility Decoy
Mesmer Utility Defender
Mesmer Utility Feedback
Mesmer Utility Illusion of Life
Mesmer Utility Mantra of Concentration
Mesmer Utility Mantra of Distraction
Mesmer Utility Mantra of Pain
Mesmer Utility Mantra of Resolve
Mesmer Utility Mimic
Mesmer Utility Mirror Images
Mesmer Utility Null Field
Mesmer Utility Portal
Mesmer Utility Signet of Domination
Mesmer Utility Signet of Illusions
Mesmer Utility Signet of Inspiration
Mesmer Utility Signet of Midnight
Mesmer Utility Veil
Mesmer Virtuoso Elite
Mesmer Virtuoso Heal
Necromancer Harbinger Elite
Necromancer Harbinger Heal
Necromancer Ritualist Elite
Necromancer Ritualist Heal
Ranger Archer Elite
Ranger Archer Heal
Ranger Elite Entangle
Ranger Utility Flame Trap
Ranger Utility Frost Spirit
Ranger Utility Frost Trap
Ranger Utility Glyph of Alignment
Ranger Utility Glyph of Equality
Ranger Utility Glyph of the Tides
Ranger Utility Guard
Ranger Utility Lightning Reflexes
Ranger Utility Muddy Terrain
Ranger Utility Protect Me
Ranger Utility Quickening Zephyr
Ranger Utility Sharpening Stone
Ranger Utility Sic 'Em
Ranger Utility Signet of Stone
Ranger Utility Signet of the Hunt
Ranger Utility Spike Trap
Ranger Utility Stone Spirit
Ranger Utility Storm Spirit
Ranger Utility Sun Spirit
Ranger Utility Viper's Nest
Thief Collector Elite
Thief Collector Heal
Thief Deadeye Elite
Thief Deadeye Heal
Thief Heal Signet of Malice
Thief Utility Shadow Refuge
Thief Utility Signet of Agility
Thief Utility Signet of Shadows
Warrior Elite Rampage
Warrior Elite Signet of Rage
Warrior Paragon Elite
Warrior Paragon Heal
Warrior Utility Balanced Stance
Warrior Utility Banner of Defense
Warrior Utility Banner of Discipline
Warrior Utility Banner of Strength
Warrior Utility Banner of Tactics
Warrior Utility Bull's Charge
Warrior Utility Endure Pain
Warrior Utility Fear Me
Warrior Utility Frenzy
Warrior Utility Kick
Warrior Utility Signet of Might
Warrior Utility Stomp
Warrior Utility Throw Bolas
@e1UFi
Progress Achievement Desert Highlands Mount Race
@e4FK5
Objectives
Player Combat
@e5owB
PvP Season 15
@e6g7L
Basic Cloth Rack
Basic Leather Rack
Black Lion Expedition Board
Crystallized Magic Collector
Marker Revive Orb
@eAu0u
Achievement Wintersday Weekly
AchievementCategory Wintersday Daily
AchievementCategory Wintersday Presence
Progress Achievement Wintersday Weekly
@eBX+t
Wood Bridge 	2	1-4
@eCVTp
Obsolete
Obsolete 2
Obsolete 3
@eDqHf
Bundle Barrel
Bundle Bomb
Bundle Branch
Bundle Broken Plank
Bundle Cattle Prod
Bundle Common Cattle Prod
Bundle Cow Leg
Bundle Cow Pie
Bundle Crate
Bundle Dolyak Treat Bag
Bundle Dwarven Powder Keg
Bundle Egg
Bundle Egg Drake
Bundle Egg Skale
Bundle Elite
Bundle Ettin Club
Bundle Event Alpine Seraph Package
Bundle Event Regrown Ale Mug
Bundle Frying Pan
Bundle Green Plant
Bundle Harpy Pheromones
Bundle Meat Stick
Bundle Metal Bar
Bundle Pirate Shovel
Bundle Plank
Bundle Poison Bucket
Bundle Rock
Bundle Rock Spire
Bundle Shovel
Bundle Test
Bundle Troll Runestone
Bundle Truffle
Bundle Undead Arm
Catapult Bundle Test
Player Catapult Test
Poison Pod
Test Death
Test Sword
@eILkU
Cave Ice 01
Cave Ice 02
@eT9JJ
NOT USED 	2	5-9
@eUFg+
Elementalist
Engineer
Guardian
Mesmer
Necromancer
Ranger
Reckoner
Thief
Warrior
@eVGjh
WvW Hero's Weapon Axe
WvW Hero's Weapon Dagger
WvW Hero's Weapon Focus
WvW Hero's Weapon Greatsword
WvW Hero's Weapon Hammer
WvW Hero's Weapon Longbow
WvW Hero's Weapon Mace
WvW Hero's Weapon Pistol
WvW Hero's Weapon Rifle
WvW Hero's Weapon Scepter
WvW Hero's Weapon Shield
WvW Hero's Weapon Shortbow
WvW Hero's Weapon Spear
WvW Hero's Weapon Staff
WvW Hero's Weapon Sword
WvW Hero's Weapon Torch
WvW Hero's Weapon Trident
WvW Hero's Weapon Warhorn
@eXZhe
PR Drowned Blue
PR Drowned Green
PR Drowned Red
PR Drowned Red Coral
PR Giant
@eYnlY
Skin Bloodstone Backpack
Skin Bloodstone Crown Heavy
Skin Bloodstone Crown Light
Skin Bloodstone Crown Medium
@eZeFu
Camera	2	1-4
Location Camera 	2	1-4
@eao+I
Aetherized Weapon Axe
Aetherized Weapon Dagger
Aetherized Weapon Focus
Aetherized Weapon Greatsword
Aetherized Weapon Hammer
Aetherized Weapon Longbow
Aetherized Weapon Longbow PvP
Aetherized Weapon Mace
Aetherized Weapon Pistol
Aetherized Weapon Rifle
Aetherized Weapon Scepter
Aetherized Weapon Shield
Aetherized Weapon Shortbow
Aetherized Weapon Shortbow PvP
Aetherized Weapon Spear
Aetherized Weapon Speargun
Aetherized Weapon Staff
Aetherized Weapon Sword
Aetherized Weapon Torch
Aetherized Weapon Trident
Aetherized Weapon Warhorn
Item MTX Dreamthistle Axe
Item MTX Dreamthistle Dagger
Item MTX Dreamthistle Focus
Item MTX Dreamthistle Greatsword
Item MTX Dreamthistle Hammer
Item MTX Dreamthistle Longbow
Item MTX Dreamthistle Longbow PvP
Item MTX Dreamthistle Mace
Item MTX Dreamthistle Pistol
Item MTX Dreamthistle Rifle
Item MTX Dreamthistle Scepter
Item MTX Dreamthistle Shield
Item MTX Dreamthistle Shortbow
Item MTX Dreamthistle Shortbow PvP
Item MTX Dreamthistle Spear
Item MTX Dreamthistle Speargun
Item MTX Dreamthistle Staff
Item MTX Dreamthistle Sword
Item MTX Dreamthistle Torch
Item MTX Dreamthistle Trident
Item MTX Dreamthistle Warhorn
Item MTX Fused Axe
Item MTX Fused Dagger
Item MTX Fused Focus
Item MTX Fused Greatsword
Item MTX Fused Hammer
Item MTX Fused Longbow
Item MTX Fused Longbow PvP
Item MTX Fused Mace
Item MTX Fused Pistol
Item MTX Fused Rifle
Item MTX Fused Scepter
Item MTX Fused Shield
Item MTX Fused Shortbow
Item MTX Fused Shortbow PvP
Item MTX Fused Staff
Item MTX Fused Sword
Item MTX Fused Torch
Item MTX Fused Warhorn
MTX Braham Mace
MTX Braham Shield
@eewDv
Skin Wintersday Plush Axe
Skin Wintersday Plush Dagger
Skin Wintersday Plush Focus
Skin Wintersday Plush Greatsword
Skin Wintersday Plush Hammer
Skin Wintersday Plush Longbow
Skin Wintersday Plush Mace
Skin Wintersday Plush Pistol
Skin Wintersday Plush Rifle
Skin Wintersday Plush Scepter
Skin Wintersday Plush Shield
Skin Wintersday Plush Shortbow
Skin Wintersday Plush Spear
Skin Wintersday Plush Staff
Skin Wintersday Plush Sword
Skin Wintersday Plush Torch
Skin Wintersday Plush Warhorn
Skin Wintersday Sacred Solstice Axe
Skin Wintersday Sacred Solstice Dagger
Skin Wintersday Sacred Solstice Focus
Skin Wintersday Sacred Solstice Greatsword
Skin Wintersday Sacred Solstice Hammer
Skin Wintersday Sacred Solstice Longbow
Skin Wintersday Sacred Solstice Mace
Skin Wintersday Sacred Solstice Pistol
Skin Wintersday Sacred Solstice Rifle
Skin Wintersday Sacred Solstice Scepter
Skin Wintersday Sacred Solstice Shield
Skin Wintersday Sacred Solstice Spear
Skin Wintersday Sacred Solstice Staff
Skin Wintersday Sacred Solstice Sword
Skin Wintersday Sacred Solstice Torch
Skin Wintersday Sacred Solstice Warhorn
Skin Wintersday Snowdrift Axe
Skin Wintersday Snowdrift Dagger
Skin Wintersday Snowdrift Focus
Skin Wintersday Snowdrift Greatsword
Skin Wintersday Snowdrift Hammer
Skin Wintersday Snowdrift Longbow
Skin Wintersday Snowdrift Mace
Skin Wintersday Snowdrift Pistol
Skin Wintersday Snowdrift Rifle
Skin Wintersday Snowdrift Scepter
Skin Wintersday Snowdrift Shield
Skin Wintersday Snowdrift Shortbow
Skin Wintersday Snowdrift Spear
Skin Wintersday Snowdrift Staff
Skin Wintersday Snowdrift Sword
Skin Wintersday Snowdrift Torch
Skin Wintersday Snowdrift Warhorn
Skin Wintersday Starry Solstice Axe
Skin Wintersday Starry Solstice Dagger
Skin Wintersday Starry Solstice Focus
Skin Wintersday Starry Solstice Greatsword
Skin Wintersday Starry Solstice Hammer
Skin Wintersday Starry Solstice Longbow
Skin Wintersday Starry Solstice Mace
Skin Wintersday Starry Solstice Pistol
Skin Wintersday Starry Solstice Rifle
Skin Wintersday Starry Solstice Scepter
Skin Wintersday Starry Solstice Shield
Skin Wintersday Starry Solstice Spear
Skin Wintersday Starry Solstice Staff
Skin Wintersday Starry Solstice Sword
Skin Wintersday Starry Solstice Torch
Skin Wintersday Starry Solstice Warhorn
Skin Wintersday Sugardrift Axe
Skin Wintersday Sugardrift Dagger
Skin Wintersday Sugardrift Focus
Skin Wintersday Sugardrift Greatsword
Skin Wintersday Sugardrift Hammer
Skin Wintersday Sugardrift Longbow
Skin Wintersday Sugardrift Mace
Skin Wintersday Sugardrift Pistol
Skin Wintersday Sugardrift Rifle
Skin Wintersday Sugardrift Scepter
Skin Wintersday Sugardrift Shield
Skin Wintersday Sugardrift Shortbow
Skin Wintersday Sugardrift Spear
Skin Wintersday Sugardrift Staff
Skin Wintersday Sugardrift Sword
Skin Wintersday Sugardrift Torch
Skin Wintersday Sugardrift Warhorn
@ehWeI
Mesmer Chaos
Mesmer Domination
Mesmer Dueling
Mesmer Illusions
Mesmer Inspiration
Mesmer Mirage
Mesmer Virtuoso
@eputL
AchievementCategory Activities
AchievementCategory Special Event
@ey/yc
Recipe Gift of Wood
@ey6TF
Mushroom Queen
@eyy1+
Cave 01
@f/BHc
Agony Buff
@f/QqR
Army Olmakhan
@f/cll
Marker Wintersday Exit
Marker Wintersday Vendor Weekly
Wintersday Seimur
@f3qMc
Warrior Adrenaline Stage 	1	1-3
@f4bgV
DELETE ME
@f4fLC
Common Boon Protection
Common Fury
Common Knockdown
@f6qHq
Dark Library
Desert Griffon Finale
Desert Highlands
Desert Library
Desert Oasis
Desert Palace
Desert Rift
Desert River
Desert Torment
@f92gV
Forged Shieldbearer Shield Throw
@f9Esc
Dye Alemoot
Dye Exodus
Dye Havroun
Dye Hunt
Dye Legend
Dye Spirits
@fD2Be
Bloomhunger Charge 	2	1-4
@fGMdD
Progress Mail Carrier Anniversary
Progress Mail Carrier Revenant
@fIpVu
Legendary Expansion 3 Axe
Legendary Expansion 3 Dagger
Legendary Expansion 3 Focus
Legendary Expansion 3 Greatsword
Legendary Expansion 3 Hammer
Legendary Expansion 3 Mace
Legendary Expansion 3 Pistol
Legendary Expansion 3 Rifle
Legendary Expansion 3 Scepter
Legendary Expansion 3 Shield
Legendary Expansion 3 Staff
Legendary Expansion 3 Sword
Legendary Expansion 3 Torch
Legendary Expansion 3 Warhorn
@fKGic
Progress Achievement Explorer Desert
Progress Achievement Explorer Desert Highlands
Progress Achievement Explorer Desert Oasis
Progress Achievement Explorer Desert Palace
Progress Achievement Explorer Desert River
Progress Achievement Explorer Desert Torment
@fLX2D
MONSTER ONLY Norn NPC Shapeshifter
@fNQFW
Combat Survey
Event
PvP Survey
Quest
Starting Survey
UI Survey
WvW Survey
@fOhzD
Regrown Blood
@fOnMh
Centaur War Beast Transformation
Jellyfish Transform
Snow Leopard Transform
Transform Charr Car
Transform Event Dolyak
Transform Event Skritt
Transform Ooze
@fSz5M
Earth Djinn Intelligence
Lurk Earth Djinn
Unlurk Earth Djinn
@fTNde
Tutorial Intermediate
@fTrFv
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@fUm2a
Cave 01
Cave 02
@fWPEv
PvP Reward Legendary Axe
PvP Reward Legendary Dagger
PvP Reward Legendary Focus
PvP Reward Legendary Greatsword
PvP Reward Legendary Hammer
PvP Reward Legendary Harpoon
PvP Reward Legendary Mace
PvP Reward Legendary Pistol
PvP Reward Legendary Rifle
PvP Reward Legendary Scepter
PvP Reward Legendary Shield
PvP Reward Legendary Speargun
PvP Reward Legendary Staff
PvP Reward Legendary Sword
PvP Reward Legendary Torch
PvP Reward Legendary Trident
PvP Reward Legendary Warhorn
@fYU5V
Cave Ice
@fYu1G
Mad King Feast
Mad King Scarecrow
@ffsRd
Item MTX Glider Equinox Wings
@fgI6n
Bundle Event Wetland Blopp Countermeasure
Bundle Event Wetland Corrupted Stump
Bundle Event Wetland Giant Pearl
Bundle Event Wetland Golem Energy Core
Bundle Event Wetland Golem Part Arm
Bundle Event Wetland Golem Part Body
Bundle Event Wetland Golem Part Head
Bundle Event Wetland Golem Part Leg
Bundle Event Wetland Inquest Golem Arm
Bundle Event Wetland Inquest Golem Body
Bundle Event Wetland Inquest Golem Head
Bundle Event Wetland Inquest Golem Leg
Bundle Event Wetland Sylvari Mortar Seed
Bundle Event Wetland Sylvari Turret Seed
Bundle Event Wetland Unconscious Skritt
@fgqR7
Skin Exotic Jade Tech Axe
Skin Exotic Jade Tech Dagger
Skin Exotic Jade Tech Focus
Skin Exotic Jade Tech Greatsword
Skin Exotic Jade Tech Hammer
Skin Exotic Jade Tech Mace
Skin Exotic Jade Tech Pistol
Skin Exotic Jade Tech Rifle
Skin Exotic Jade Tech Scepter
Skin Exotic Jade Tech Shield
Skin Exotic Jade Tech Staff
Skin Exotic Jade Tech Sword
Skin Exotic Jade Tech Torch
Skin Exotic Jade Tech Warhorn
@fjXUI
Bundle Flame Ram Blueprint Infinite
Flame Ram Blueprint Infinite
WvW Flame Ram Blueprint Bundle Infinite
@fk3HC
Rock Gazelle Intelligence
Unlurk Rock Gazelle
@flzun
Effect Glider Geomancer
Effect Glider Geomancer Charr
Item MTX Glider Geomancer
@forvp
NavigationLinkDef 	2	2-250
NavigationNodeDef 	2	1-186
NavigationLinkDef
NavigationNodeDef
@fsj/T
Mini Pet Wintersday Doll
Mini Pet Wintersday Ventari
@fxNKn
Cave 01
@fzmDh
Cave Machine
@g0eUD
PvP Season 29
@g3eSM
Jungle Gold Sentry Golem
@gAyDU
Skin Slumbering Lightborne Axe
Skin Slumbering Lightborne Dagger
Skin Slumbering Lightborne Focus
Skin Slumbering Lightborne Greatsword
Skin Slumbering Lightborne Hammer
Skin Slumbering Lightborne Mace
Skin Slumbering Lightborne Pistol
Skin Slumbering Lightborne Rifle
Skin Slumbering Lightborne Scepter
Skin Slumbering Lightborne Shield
Skin Slumbering Lightborne Spear
Skin Slumbering Lightborne Staff
Skin Slumbering Lightborne Sword
Skin Slumbering Lightborne Torch
Skin Slumbering Lightborne Warhorn
@gBRgQ
Achievement Desert Palace Lore Book
Achievement Desert Palace Mount Race
@gEfNg
Skin Blood Moon Axe
Skin Blood Moon Dagger
Skin Blood Moon Focus
Skin Blood Moon Greatsword
Skin Blood Moon Hammer
Skin Blood Moon Mace
Skin Blood Moon Pistol
Skin Blood Moon Rifle
Skin Blood Moon Scepter
Skin Blood Moon Shield
Skin Blood Moon Spear
Skin Blood Moon Staff
Skin Blood Moon Sword
Skin Blood Moon Torch
Skin Blood Moon Warhorn
@gEl6x
Buff Awakened Artifact Keeper Minion
@gFof3
Alpine
Arctic
Arid
Cliff
Deep
Desert
FlameFrost
Forest
Halloween
Jade
Jade Forest
Jade Ocean
Jade Sea
Jewel
Jungle
Lava
Magic
Ocean
Plains
PvP
Regrown
Renewed
Risen
River
Rocky
Ruins
Sea
Shore
Sky
Sky Mists
Sky Rise
Sky Spire
Sulfur
Upland
Valley
Wetland
Wild
Wintersday
WvW
@gKXEj
Achievement
Achievement Chests
Achievement Tab
Achievement Threshold
Attributes Quick Assignment
Auto-Attack
Boon
Build Templates
Bundles
Camera Control
Combo
Condition
Crafting
Crafting Discipline
Crafting Refinement
Currency
Death
Dodge
Downed
Downed Penalty
Elementalist Attunement
Endurance
Engineer Tool Belt
Environment Objects
Equip
Equipment Broken
Equipment Damaged
Equipment Templates
Equipment Templates 2
Events
Gem Store Purchase
Guardian Virtues
Healing
Hint Panel
Hold Skills
Jumping
Laurels
Leveling Up
Looting
Mail
Mail Full
Map Travel
Mesmer Shatters
Meta Events
Movement
Necromancer Life Force
Out Of Range
Party Invite
Personal Story
Potions
PvP Joining Games
PvP Returning to Lobby
PvP Returning to PvE
PvP Tutorial
Ranger Pet Charm
Ranger Pet Controls
Ranger Pet Panel
Ranger Pet Swap
Renown Rewards
Resource Nodes
Revive
Salvage Kits
Seige
Select Stats
Skill Unlocking
Skills
Story
Switching Skills
Thief Steal
Tougher Challenges
Trait Points
Underwater
Upgrade Components
Warrior Adrenaline
Waypoint
Weapon Skills
Weapon Slot
Weapon Swap
WvW Panel
WvW Score
WvW Skirmish Rewards
WvW Supply
@gKj58
Buff Nightmare Court Darkening Heart
Buff Nightmare Court Disguise
@gLTRj
PvP Season 02
@gP/tk
Dye Exclusive Abyssal Sea
Dye Exclusive Darkness
Dye Exclusive Decay
Dye Exclusive Grave
Dye Exclusive Risen
Dye Exclusive Worn Bone
@gVbD8
Asura Female
Asura Male
Charr Female
Charr Male
Human Female
Human Male
Norn Female
Norn Male
Sylvari Male
@gY4m8
Sector Arch Battle Bay East
Sector Arch Battle Bay West
Sector Arch Battle East
Sector Arch Battle North
Sector Arch Battle South
@gaxZB
NavigationLinkDef 	2	2-24,26-38
NavigationNodeDef 	2	2-25
NavigationLinkDef
NavigationNodeDef
@gbKuN
Transform Quaggan Black
Transform Quaggan Blue
Transform Quaggan Green
@gciAq
MONSTER ONLY Alpine Raptor Unarmed
MONSTER ONLY Armor Fish Unarmed
MONSTER ONLY Bat Unarmed
MONSTER ONLY Bat Vampire Unarmed
MONSTER ONLY Bear Unarmed
MONSTER ONLY Boar Unarmed
MONSTER ONLY Bull Unarmed
MONSTER ONLY Cat Unarmed Stalker
MONSTER ONLY Crab Unarmed
MONSTER ONLY Deer Unarmed
MONSTER ONLY Devourer Unarmed
MONSTER ONLY Devourer Unarmed Siege
MONSTER ONLY Drake Ice
MONSTER ONLY Drake Ice Champion
MONSTER ONLY Drake Ice Hatchling
MONSTER ONLY Drake Marsh
MONSTER ONLY Drake Marsh Champion
MONSTER ONLY Drake Marsh Hatchling
MONSTER ONLY Drake River
MONSTER ONLY Drake River Champion
MONSTER ONLY Drake River Hatchling
MONSTER ONLY Drake Salamander
MONSTER ONLY Drake Salamander Champion
MONSTER ONLY Drake Salamander Hatchling
MONSTER ONLY Drake Unarmed
MONSTER ONLY Eagle Unarmed
MONSTER ONLY Griffon Air Unarmed
MONSTER ONLY Griffon Land Unarmed
MONSTER ONLY Griffon Unarmed
MONSTER ONLY Grub Forest Unarmed
MONSTER ONLY Grub Unarmed
MONSTER ONLY Insect Unarmed
MONSTER ONLY Jellyfish Unarmed
MONSTER ONLY Minotaur Bull Unarmed
MONSTER ONLY Minotaur Unarmed
MONSTER ONLY Moa Unarmed Red
MONSTER ONLY Moa Unarmed White
MONSTER ONLY Moa Unarmed Yellow
MONSTER ONLY Rabbit Unarmed
MONSTER ONLY Raptor Unarmed
MONSTER ONLY Rat Unarmed
MONSTER ONLY Rock Dog Unarmed
MONSTER ONLY Shark Fresh Water
MONSTER ONLY Shark Unarmed
MONSTER ONLY Sheep Unarmed
MONSTER ONLY Skale Unarmed
MONSTER ONLY Spider Unarmed
MONSTER ONLY Termite Unarmed
MONSTER ONLY Troll Jungle Unarmed
MONSTER ONLY Troll Snow
MONSTER ONLY Troll Unarmed
MONSTER ONLY Wolf Unarmed
MONSTER ONLY Wolf Unarmed Snow
MONSTER ONLY Wurm Unarmed
MONSTER ONLY Wurm Unarmed Siege
@gfiCK
QA Hench Elementalist
QA Hench Engineer
QA Hench Guardian
QA Hench Mesmer
QA Hench Necromancer
QA Hench Ranger
QA Hench Thief
QA Hench Warrior
@gkMTr
AudioDef
@gl5OR
AudioDef
@gltdI
PvP Arrow Cart Controller
@gnX02
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@gorFx
Skin Mist Warrior Axe
Skin Mist Warrior Dagger
Skin Mist Warrior Focus
Skin Mist Warrior Greatsword
Skin Mist Warrior Hammer
Skin Mist Warrior Mace
Skin Mist Warrior Pistol
Skin Mist Warrior Rifle
Skin Mist Warrior Scepter
Skin Mist Warrior Shield
Skin Mist Warrior Staff
Skin Mist Warrior Sword
Skin Mist Warrior Torch
Skin Mist Warrior Warhorn
@gpM7g
Alpine Home Keep East
Alpine Home Keep North
Alpine Home Keep West
@gpMez
Jungle Tendril Champion
Jungle Tendril Dragon
Jungle Tendril Elite
Jungle Tendril Hatchling
Jungle Tendril Hatchling Dragon
Jungle Tendril Hatchling Summoned
Jungle Tendril Veteran
@gqtM1
Offering Dragon
Offering Estate
Offering Garden
@grZRW
NavigationLinkDef 	2	2-32,34-279
NavigationNodeDef 	2	2-29,31-219
NavigationLinkDef
NavigationNodeDef
@gtmk8
Recipe Gift of Color
Recipe Gift of Water
Recipe Liquid Flame
@guX4m
Jungle Beetle Ambient
Jungle Beetle Sprayer
@gwO5+
UNUSED 	2	1-5
@gxFxE
UNUSED 	2	1-5
UNUSED
Unused 12
@gynZe
Cave 01
@h2NfH
Bundle Trebuchet Blueprint Infinite
Trebuchet Blueprint Infinite
WvW Trebuchet Blueprint Bundle Infinite
@h4bSy
Service Bank Blue
Service Bank Green
Service Bank Red
@h6rvF
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@hEk8M
Item Mini Champion Braham
Item Mini Champion Ryland
Mini Champion Braham
Mini Champion Ryland
@hIcQ5
Audio Water
@hNUxG
Dye Exclusive Carnage Orange
Dye Exclusive Crushed Bone
Dye Exclusive Eerie Purple
Dye Exclusive Ember Red
Dye Exclusive Harrowing Maroon
@hNiMN
MONSTER ONLY Charr NPC Axe
MONSTER ONLY Charr NPC Bow
MONSTER ONLY Charr NPC Dagger
MONSTER ONLY Charr NPC Focus
MONSTER ONLY Charr NPC Mace
MONSTER ONLY Charr NPC Pistol
MONSTER ONLY Charr NPC Rifle
MONSTER ONLY Charr NPC Scepter
MONSTER ONLY Charr NPC Shield
MONSTER ONLY Charr NPC Staff
MONSTER ONLY Charr NPC Sword
MONSTER ONLY Guard Rifle
MONSTER ONLY Guard Shield
MONSTER ONLY Lionguard Focus
MONSTER ONLY Lionguard Hammer Spear
MONSTER ONLY Lionguard Mace
MONSTER ONLY Lionguard Pistol
MONSTER ONLY Lionguard Scepter
MONSTER ONLY Lionguard Scepter Trident
MONSTER ONLY Lionguard Shield
MONSTER ONLY Lionguard Warhorn
MONSTER ONLY NPC Axe
MONSTER ONLY NPC Bow
MONSTER ONLY NPC Dagger
MONSTER ONLY NPC Focus
MONSTER ONLY NPC Greatsword
MONSTER ONLY NPC Hammer
MONSTER ONLY NPC Logan Mace
MONSTER ONLY NPC Logan Shield
MONSTER ONLY NPC Logan Spear
MONSTER ONLY NPC Logan Staff
MONSTER ONLY NPC Logan Sword
MONSTER ONLY NPC Mace
MONSTER ONLY NPC Pistol
MONSTER ONLY NPC Rifle
MONSTER ONLY NPC Rytlock Rifle
MONSTER ONLY NPC Rytlock Sword
MONSTER ONLY NPC Scepter
MONSTER ONLY NPC Shield
MONSTER ONLY NPC Staff
MONSTER ONLY NPC Sword
MONSTER ONLY NPC Torch
MONSTER ONLY NPC Unarmed
MONSTER ONLY NPC Warhorn
MONSTER ONLY Norn Hunter Bow
MONSTER ONLY Norn Hunter Spear
MONSTER ONLY Norn NPC Bear Form
MONSTER ONLY Norn NPC Bear Shaman
MONSTER ONLY Norn NPC Leopard Form
MONSTER ONLY Norn NPC Leopard Shaman
MONSTER ONLY Norn NPC Raven Form
MONSTER ONLY Norn NPC Raven Shaman
MONSTER ONLY Norn NPC Wolf Form
MONSTER ONLY Norn NPC Wolf Shaman
MONSTER ONLY Norn Warrior Axe
MONSTER ONLY Norn Warrior Hammer
MONSTER ONLY Norn Warrior Hammer Spear
MONSTER ONLY Norn Warrior Shield
MONSTER ONLY Priory Dagger
MONSTER ONLY Priory Explorer Bow
MONSTER ONLY Priory Explorer Hammer
MONSTER ONLY Priory Explorer Pistol
MONSTER ONLY Priory Explorer Spear
MONSTER ONLY Priory Explorer Speargun
MONSTER ONLY Priory Explorer Trident
MONSTER ONLY Priory Explorer Warhorn
MONSTER ONLY Priory Focus
MONSTER ONLY Priory Pistol
MONSTER ONLY Priory Scepter
MONSTER ONLY Priory Scepter Trident
MONSTER ONLY Priory Shield
MONSTER ONLY Priory Staff
MONSTER ONLY Priory Sword
MONSTER ONLY Seraph Bow
MONSTER ONLY Seraph Shield
MONSTER ONLY Seraph Sword
MONSTER ONLY Seraph Warhorn
MONSTER ONLY Sylvari Warden Axe
MONSTER ONLY Sylvari Warden Bow
MONSTER ONLY Sylvari Warden Focus
MONSTER ONLY Sylvari Warden Scepter
MONSTER ONLY Sylvari Warden Shield
MONSTER ONLY Sylvari Warden Spear
MONSTER ONLY Sylvari Warden Speargun
MONSTER ONLY Sylvari Warden Staff
MONSTER ONLY Sylvari Warden Sword
MONSTER ONLY Sylvari Warden Trident
MONSTER ONLY Vigil Greatsword
MONSTER ONLY Vigil Recruit Shield
MONSTER ONLY Vigil Recruit Sword
MONSTER ONLY Vigil Rifle
MONSTER ONLY Vigil Shield
MONSTER ONLY Vigil Sword
MONSTER ONLY Vigil Tactician Pistol
MONSTER ONLY Vigil Tactician Rifle
MONSTER ONLY Vigil Tactician Warhorn
MONSTER ONLY Vigil Warmaster Focus
MONSTER ONLY Vigil Warmaster Pistol
MONSTER ONLY Vigil Warmaster Scepter
MONSTER ONLY Vigil Warmaster Scepter Trident
MONSTER ONLY Vigil Warmaster Shield
@hNvCA
Exalted
@hXJum
MONSTER ONLY Norn NPC Shapeshifter
Skritt Transform
Snow Leopard Unarmed
@hYECQ
Skin Order Priory Heavy Boots
Skin Order Priory Heavy Coat
Skin Order Priory Heavy Gloves
Skin Order Priory Heavy Helm
Skin Order Priory Heavy Leggings
Skin Order Priory Heavy Shoulders
Skin Order Priory Light Boots
Skin Order Priory Light Coat
Skin Order Priory Light Gloves
Skin Order Priory Light Helm
Skin Order Priory Light Leggings
Skin Order Priory Light Shoulders
Skin Order Priory Medium Boots
Skin Order Priory Medium Coat
Skin Order Priory Medium Gloves
Skin Order Priory Medium Helm
Skin Order Priory Medium Leggings
Skin Order Priory Medium Shoulders
@hZe4g
Mail Carrier Wizard
Progress Mail Carrier Wizard
@haniV
Buff Guardian Elite Renewed Focus
Buff Guardian Elite Signet of Courage
Buff Guardian Heal Signet of Resolve
Buff Guardian Utility Bow of Truth
Buff Guardian Utility Hallowed Ground
Buff Guardian Utility Merciful Intervention
Buff Guardian Utility Sanctuary
Buff Guardian Utility Signet of Judgment
Buff Guardian Utility Signet of Mercy
Buff Guardian Utility Signet of Wrath
Buff Guardian Utility Sword of Justice
Guardian Elite Renewed Focus
Guardian Elite Signet of Courage
Guardian Heal Signet of Resolve
Guardian Utility Bow of Truth
Guardian Utility Hallowed Ground
Guardian Utility Hammer of Wisdom
Guardian Utility Merciful Intervention
Guardian Utility Purging Flames
Guardian Utility Sanctuary
Guardian Utility Signet of Mercy
Guardian Utility Signet of Wrath
Guardian Utility Sword of Justice
@hcUmg
Forged Officer Call Fire
@hdOlB
Infinite Molten Quick
Infinite Sky Quick
Infinite Snow Quick
@hfiGY
Campfire 	2	1-4
@hj9cx
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@hmwQk
Cave 02
Cave 03
Cave Ice 01
@homE6
Engineer Gadget Mortar
Engineer Gadget Turret Flame
Engineer Gadget Turret Harpoon
Engineer Gadget Turret Net
Engineer Gadget Turret Rifle
Engineer Gadget Turret Rocket
Engineer Gadget Turret Thumper
Entangle Binding Roots
Gadget Crystal Dragon Imprisonment
Gadget Crystal Dragon Prison
Sylvari Turret Binding Roots
Sylvari Turret Seed Blue
Sylvari Turret Seed Green
Sylvari Turret Seed Red
Sylvari Turret Seed Yellow
@huzLT
Effect Glider Wild Magic
Effect Glider Wild Magic Asura
Effect Glider Wild Magic Charr
Effect Glider Wild Magic Norn
@hwPsr
Skin Exotic Rift Hunter Heavy Boots
Skin Exotic Rift Hunter Heavy Coat
Skin Exotic Rift Hunter Heavy Gloves
Skin Exotic Rift Hunter Heavy Helm
Skin Exotic Rift Hunter Heavy Leggings
Skin Exotic Rift Hunter Heavy Shoulders
Skin Exotic Rift Hunter Light Boots
Skin Exotic Rift Hunter Light Coat
Skin Exotic Rift Hunter Light Gloves
Skin Exotic Rift Hunter Light Helm
Skin Exotic Rift Hunter Light Leggings
Skin Exotic Rift Hunter Light Shoulders
Skin Exotic Rift Hunter Medium Boots
Skin Exotic Rift Hunter Medium Coat
Skin Exotic Rift Hunter Medium Gloves
Skin Exotic Rift Hunter Medium Helm
Skin Exotic Rift Hunter Medium Leggings
Skin Exotic Rift Hunter Medium Shoulders
@hyQqR
Boon Aegis
Boon Alacrity
Boon Fury
Boon Might
Boon Protection
Boon Quickness
Boon Regeneration
Boon Resistance
Boon Resolution
Boon Stability
Boon Swiftness
Boon Vigor
Branded Slow
Buff Agony
Buff Common Blocking
Buff Common Chaos Aura
Buff Common Dark Aura
Buff Common Do Nothing
Buff Common Fire Aura
Buff Common Frost Aura
Buff Common Light Aura
Buff Common Magnetic Aura
Buff Common Revealed
Buff Common Shocking Aura
Buff Common Stability
Buff Common Unshakable
Buff Determined
Buff Determined Downed
Buff Downed
Buff Drunk
Buff Freeze
Buff Fury
Buff Grawl Earth
Buff Grawl Frenzy
Buff Harmless
Buff Invisibility
Buff Invulnerability
Buff Player Catapult Test
Buff Player Damage Only
Buff Poison
Buff Protection
Buff PvP Light Ray Blue
Buff PvP Light Ray Red
Buff Regeneration
Buff Resolution
Buff Resurrection
Buff Retaliation
Buff Swiftness
Buff Take Aim
Buff Vengeance
Buff Vigor
Condition Bleeding
Condition Burning
Condition Chilled
Condition Confusion
Condition Cripple
Condition Daze
Condition Fear
Condition Immobilize
Condition Poison
Condition Slow
Condition Stun
Condition Taunt
Condition Torment
Condition Vulnerability
Condition Weakness
@i1QXp
Transformation Fishing Fishing Rod
@i3h6t
DEPRECATED 	2	1-3
@i454E
Lurk Jade Construct
@iAurc
Skin MTX Fishing Rod Kraken's Grasp
@iL4m7
Cave 01
@iLrE+
Buff SAB Heart 	1	0-6
DELETE 	2	2-4
DELETE
DELETE ME
@iMLk1
Item MTX Giant Folding Fan Backpack
Item MTX Giant Folding Fan Glider
Skin MTX Giant Folding Fan Glider Backpack
@iNjiE
REPLACE
@iO8ud
Recipe Gift of Ice
Recipe Gift of Music
Recipe Quicksilver
Recipe Statue Shark
Recipe Statue Unicorn
@iOuhF
Recipe Focus Precursor T	1	1-3
Recipe Egg Cloud
Recipe Swiftly Scrambled Eggs
Trophy Anya Song
Trophy Chicken Scrambler
Trophy Chickenado
Trophy Coddler Song
Trophy Evening Song
Trophy Learn Minstrel Song
Trophy Minstrel Song
Trophy Moletariate Song
Trophy Ode Ascalon
Trophy Ode High Wizard
Trophy Ode Ironhammer
Trophy Ode Mai Trin
Trophy Ode Morgan
Trophy Ode Shiny
Trophy Out of Cluck
Trophy Peneloopee Song
Trophy Penzan Song
Trophy Quaggan Pearl
Trophy Raven Eggs
Trophy Rotten Eggs
Trophy Uzolan Song
Trophy Weather Storm
Trophy Zephyrites Song
@iPdtL
Cave 01
Cave 02
@iR46S
Mini Chickenado
Mini Pet Frostbite
Slot_5
@iSIJU
Jungle Point 	1	185-198
@iSJiK
Ranger Pet Phoenix
Ranger Pet Pig Wallow
Ranger Pet Siege Turtle
@iXA2N
C3 Q3 Human
C3 Q5 Human
C3 Q7 Human
@iXMWv
Effect Glider Dreamwalker
Effect Glider Dreamwalker Asura
Effect Glider Dreamwalker Charr
Effect Glider Dreamwalker Norn
@iXNVp
Toy MTX Pet Dog Basenji
@iXQ3V
Cave 01
Cave Skritt 01
@iY5Cb
Bloomhunger Slam 	2	1-4
@iYe5l
Admiral
Fort Cadence
@iaPLv
NavigationLinkDef 	2	2-91
NavigationNodeDef 	2	2-59
NavigationLinkDef
NavigationNodeDef
@if5As
NavigationNodeDef 	2	2-4
NavigationLinkDef
NavigationLinkDef 02
NavigationLinkDef 03
NavigationNodeDef
@iftZR
Cave 01
@inH19
Cave Ice 01
@ioNhp
Mesmer Illusion Illusionary Berserker
Mesmer Illusion Illusionary Defender
Mesmer Illusion Illusionary Duelist
Mesmer Illusion Illusionary Lancer
Mesmer Illusion Illusionary Mage
Mesmer Illusion Illusionary Mariner
Mesmer Illusion Illusionary Rogue
Mesmer Illusion Illusionary Sharpshooter
Mesmer Illusion Illusionary Swordsman
Mesmer Illusion Illusionary Warden
Mesmer Illusion Illusionary Warlock
Mesmer Illusion Illusionary Whaler
Ogre Pet Bat
Ogre Pet Devourer Whiptail
Ogre Pet Drake Salamander
Ogre Pet Rock Dog
Pet Armor Fish
Pet Bee
Pet Beetle Sprayer
Pet Bird Eagle
Pet Bird Hawk
Pet Bird Owl
Pet Bird Raven
Pet Bird White Raven
Pet Devourer Carrion
Pet Devourer Lashtail
Pet Devourer Whiptail
Pet Drake Ice
Pet Drake Marsh
Pet Drake Reef
Pet Drake River
Pet Drake Salamander
Pet Jellyfish Blue
Pet Jellyfish Rainbow
Pet Jellyfish Red
Pet Moa Black
Pet Moa Blue
Pet Moa Pink
Pet Moa Red
Pet Moa White
Pet Otter
Pet Phoenix
Pet Pig
Pet Pig Boar
Pet Pig Siamoth
Pet Pig Wallow
Pet Pig Warthog
Pet Plant Fanged Iboga
Pet Plant Jacaranda
Pet Raptor Swiftwing
Pet Shark
Pet Siege Turtle
Pet Spider Black Widow
Pet Spider Cave
Pet Spider Forest
Pet Spider Jungle
Pet Vampire Bat
Pet Warclaw
Pet Wyvern Electric
Pet Wyvern Fire
@it84K
Buff Warrior Balanced Stance
Buff Warrior Elite Coward
Buff Warrior Utility Banner of Defense
Buff Warrior Utility Banner of Discipline
Buff Warrior Utility Banner of Strength
Buff Warrior Utility Banner of Tactics
Buff Warrior Utility Frenzy Stance
Buff Warrior Utility Signet of Might
Warrior Elite Coward
Warrior Elite Signet of Rage
Warrior Utility Balanced Stance
Warrior Utility Banner of Defense
Warrior Utility Banner of Discipline
Warrior Utility Banner of Strength
Warrior Utility Banner of Tactics
Warrior Utility Endure Pain
Warrior Utility Frenzy Stance
Warrior Utility Signet of Fury
Warrior Utility Signet of Might
Warrior Utility Signet of Stamina
@itTpe
Bundle Bar Brawl Abaddon Absinthe
Bundle Bar Brawl Balthazar Brew
Bundle Bar Brawl Broken Bottle
Bundle Bar Brawl Dwayna Draft
Bundle Bar Brawl Empty Bottle
Bundle Bar Brawl Grenth Grog
Bundle Bar Brawl Keg
@ixFRe
Skin Dungeon Estate Ministry Mace
Skin Dungeon Estate Ministry Staff
Skin Dungeon Estate Separatist Dagger
Skin MONSTER ONLY Bandit Bomb
Skin MONSTER ONLY Bandit Dagger
Skin MONSTER ONLY Bandit Saboteur Unarmed
Skin MONSTER ONLY Centaur Polearm
Skin MONSTER ONLY Corrupted Norn Sword
Skin MONSTER ONLY Dredge Pick
Skin MONSTER ONLY Ghost Axe
Skin MONSTER ONLY Ghost Dagger
Skin MONSTER ONLY Ghost Greatsword
Skin MONSTER ONLY Ghost Hammer
Skin MONSTER ONLY Ghost Mace
Skin MONSTER ONLY Ghost Scepter
Skin MONSTER ONLY Ghost Shield
Skin MONSTER ONLY Ghost Sword
Skin MONSTER ONLY Grawl Bow
Skin MONSTER ONLY Hylek Blowdart
Skin MONSTER ONLY Hylek Spear
Skin MONSTER ONLY Inquest Bomb
Skin MONSTER ONLY Inquest Hammer
Skin MONSTER ONLY Inquest Shield
Skin MONSTER ONLY Inquest Wrench
Skin MONSTER ONLY Krait Javelin
Skin MONSTER ONLY Largos Unarmed
Skin MONSTER ONLY Lionguard Mace
Skin MONSTER ONLY Mesmer Illusion Defender
Skin MONSTER ONLY Mesmer Illusion Disenchanter
Skin MONSTER ONLY Mesmer Illusion Illusionary Berserker
Skin MONSTER ONLY Mesmer Illusion Illusionary Rogue
Skin MONSTER ONLY Mesmer Illusion Illusionary Spear
Skin MONSTER ONLY Mesmer Illusion Illusionary Warlock
Skin MONSTER ONLY Mesmer Illusion Illusionary Warlock Staff
Skin MONSTER ONLY Molten Dredge Pick
Skin MONSTER ONLY NPC Logan Mace
Skin MONSTER ONLY NPC Logan Shield
Skin MONSTER ONLY Nightmare Court Torch
Skin MONSTER ONLY Norn NPC Bear Shaman
Skin MONSTER ONLY Pirate Booze
Skin MONSTER ONLY Quaggan Pirate Spear
Skin MONSTER ONLY Quaggan Spear
Skin MONSTER ONLY Skritt Bottle
Skin MONSTER ONLY Skritt Chain
Skin MONSTER ONLY Svanir Shield
Skin MONSTER ONLY Svanir Staff
Skin MONSTER ONLY Sylvari Warden Focus
Skin MONSTER ONLY Toxic Krait Javelin
Skin MONSTER ONLY Undead Abomination Hammer
Skin MONSTER ONLY Undead Coral Axe
Skin MONSTER ONLY Undead Polearm
Skin MONSTER ONLY Vigil Tactician Warhorn
Skin MONSTER ONLY Vigil Warmaster Focus
@ixKKy
Gliding Buff
Gliding Transform
@izgz5
Awakened Archer Intelligence
@j3yyB
Weapon Crit 	2	1-3
Weapon Damage 	2	1-3
@j4mOA
Test Map Cinematic Mail
@j97E5
Mini Pet Mystical Dragon
@jIHXR
AchievementCategory Story Journal General
@jK6Aj
Lunar New Year Firecracker
@jLrHn
NavigationLinkDef 	2	2-355,359,367,369,372-397,399-424,427-432,434-446,448-449,451-543,545-571,573,578-582,584-597
NavigationNodeDef 	2	2-223,227-247,249-253,255-268,270-272,274-293,296-301,305-317,319-330,332-369,371-383,387,391-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@jNxgK
Skill Awakened Mummy Swipe
@jOZcM
DEPRECATED 	3	1-3
@jTVnh
PvP Season 14
@jXNOC
Largos Fountain Underwater 	2	1-6
@jYQyn
Mini Mystical Dragon
@jbwCa
Dye Shadow Abyss
Dye Shadow Blue
Dye Shadow Green
Dye Shadow Magenta
Dye Shadow Orange
Dye Shadow Purple
Dye Shadow Red
Dye Shadow Turquoise
Dye Shadow Violet
Dye Shadow Yellow
@jejiX
Marker Nuhoch Wallow to Arrowhead Vale
Marker Nuhoch Wallow to Balthazar's Rest
Marker Nuhoch Wallow to Bristleback Chasm
Marker Nuhoch Wallow to Burnisher Quarry
Marker Nuhoch Wallow to Chak Hollow
Marker Nuhoch Wallow to Eastwatch Bluff
Marker Nuhoch Wallow to Lastgear Standing
Marker Nuhoch Wallow to Lower Tarnished Treetop
Marker Nuhoch Wallow to Northwatch Descent
Marker Nuhoch Wallow to Southwatch Creep
Marker Nuhoch Wallow to Westwatch Patch
@jgpey
Alpine Cascades 	1	0-3
Alpine Crest 	1	0-3
Alpine Eye 	1	0-3
Alpine Glacier 	1	0-3
Alpine Hall 	1	0-3
Alpine Keep 	1	0-3
Alpine Marches 	1	0-3
Alpine Monument 	1	0,2-3
Alpine Powder 	1	0-3
Alpine Slope 	1	0-3
Alpine Snowline 	1	0-3
Alpine Timberland 	1	0-3
Alpine Tundra 	1	0-3
Arid DryTop 	1	0-3
Arid Sandcastle 	1	0-3
Citadel Ash Tribune 	1	1-3
Citadel Home 	1	0-3
Complex Council 	1	0-3
Complex Home 	1	0-3
Desert Archipelago 	1	0-3
Desert Bluffs 	1	0-3
Desert Dragonfall 	1	0-3
Desert Highlands 	1	0-3
Desert Jewel 	1	0-3
Desert Oasis 	1	0-3
Desert Palace 	1	0-3
Desert River 	1	0-3
Desert Torment 	1	0-3
Divinity Throne 	1	0-3
Griffon Finale 	1	0-3
Grove Home 	1	0-3
Grove Tree 	1	0-3
Hall Activity Keg Brawl 	1	0-3
Hall Home 	1	0-3
Jade City 	1	0-3
Jade Deep 	1	0-3
Jade Forest 	1	0-3
Jade Hub 	1	0-3
Jade Isles 	1	0-3
Jade Sea 	1	0-3
Jungle Army 	1	0-3
Jungle Bloodstone 	1	0-3
Jungle Fleet 	1	0-3
Jungle Gold 	1	0-3
Jungle Roots 	1	0-3
Lava Islands 	1	0-3
Lava Lamp 	1	0-3
Magic Coast 	1	0-3
Magic Depths 	1	0-3
Magic Forest 	1	0-3
Magic Ritual 	1	0-3
Regrown Ashford 	1	0-3
Regrown Blood 	1	0-3
Regrown Brand 	1	0-3
Regrown Citadel 	1	0-3
Regrown Flame 	1	0-3
Regrown Gullet 	1	0-3
Regrown Hawke 	1	0-3
Regrown Range 	1	0-3
Risen Beachhead 	1	0-3
Risen Cliff 	1	0-3
Risen Reclaimed 	1	0-3
Risen Shore 	1	0-3
Risen Trinity 	1	0-2
Sky Dream 	1	0-3
Valley Arch 	1	0-3
Valley Claw 	1	0-3
Valley Coast 	1	0-3
Valley Divinity 	1	0-3
Valley Headland 	1	0-3
Valley Hill 	1	0-3
Valley Lost 	1	0-3
Valley Port 	1	0-3
Valley Settlement 	1	0-3
Valley Wilderness 	1	0-3
Wetland Bayou 	1	0-3
Wetland Cape 	1	0-3
Wetland Complex 	1	0-3
Wetland Glade 	1	0-3
Wetland Grotto 	1	0-3
Wetland Grove 	1	0-3
Wetland Riverside 	1	0-3
Wild Delta 	1	0-3
Wild Island 	1	0-3
Wild Maw 	1	0-3
Wild Ruins 	1	0-3
C1 Q1 Human 1
C3 Q3 Human 1
C3 Q5 Human 1
C3 Q7 Human 1
C3 Q7 Human 2
C4 Q1 1
C7 Q5 1
Competitive PvP Conquest Coast 1
Competitive PvP Conquest Coast 8
Competitive PvP Conquest Forest 1
Competitive PvP Conquest Forest 5
Desert City 1
@jiZZF
Chatter Oasis Player Asura Female
Chatter Oasis Player Asura Male
Chatter Oasis Player Human Female
Chatter Oasis Player Human Male
Chatter Oasis Player Norn Female
Chatter Oasis Player Norn Male
Chatter Oasis Player Sylvari Female
Chatter Oasis Player Sylvari Male
@jpWZ2
Item Mini Hound of Balthazar
Item Mini Nature Spirit
Item Mini Smogscale
Mini Hound of Balthazar
Mini Nature Spirit
Mini Smogscale
@jzFjJ
Ogre Intelligence
Ogre Unarmed Intelligence
Ogre Unarmed Ranged Intelligence
@k0V8z
Cave Ice 01
@k1A4i
DELETE ME
@k2YMw
Transformation Commander Marker
@k6Del
Cave 	2	1-3,5
@kEb2o
Hair Desert Dusk
Hair Elonian Wine
Hair Moonlit Night
Hair Olive
Hair Sunlight
Hair Venom
@kGvrq
PvP Season 18
@kJSGw
Jungle Point 	1	218-230
@kKMtE
Skin Exotic Woad Heavy Boots
Skin Exotic Woad Heavy Coat
Skin Exotic Woad Heavy Gloves
Skin Exotic Woad Heavy Helm
Skin Exotic Woad Heavy Leggings
Skin Exotic Woad Heavy Shoulders
Skin Exotic Woad Light Boots
Skin Exotic Woad Light Coat
Skin Exotic Woad Light Gloves
Skin Exotic Woad Light Helm
Skin Exotic Woad Light Leggings
Skin Exotic Woad Light Shoulders
Skin Exotic Woad Medium Boots
Skin Exotic Woad Medium Coat
Skin Exotic Woad Medium Gloves
Skin Exotic Woad Medium Helm
Skin Exotic Woad Medium Leggings
Skin Exotic Woad Medium Shoulders
@kNuqY
MONSTER ONLY Mantle Axe
MONSTER ONLY Mantle Mace
MONSTER ONLY Mantle Shield
MONSTER ONLY Mantle Staff
@kPAdT
Item MTX Glider Dragon Fireworks
@kQGkt
Guild Back Banner Elegant
Guild Back Banner Elegant PvP
Guild Back Banner Elegant Skin
Guild Back Banner Savage
Guild Back Banner Savage PvP
Guild Back Banner Savage Skin
@kStxl
Bundle Crab Held
Bundle Rabbit Held
@kVfY6
Adventure Beetle Feast Gold
Adventure Beetle Feast Silver
Adventure Bugs in Branches Gold
Adventure Bugs in Branches Silver
Adventure Drone Race Gold
Adventure Drone Race Silver
Adventure Flying Circus Gold
Adventure Flying Circus Silver
Adventure Shooting Gallery Gold
Adventure Shooting Gallery Silver
@kYU7N
PvP Season 24
@kb9GU
MTX Ritualist Staff
@kbpMf
Harathi Spear Female
Largos Female
Largos Male
Undead Abomination
Undead Asura Female
Undead Asura Male
Undead Charr Female
Undead Charr Male
Undead Harpy
Undead Norn Female
Undead Norn Male
@kf63T
Trait Condition Duration 	2	5,10,15,20,25,30
Trait Condition Duration Incoming 	2	2-6
Trait Healing 	1	10,20,35,50,70,100
Trait Power 	1	10,20,35,50,70,100
Trait Precision 	1	10,20,35,50,70,100
Trait Toughness 	1	10,20,35,50,70,100
Trait Vitality 	1	10,20,35,50,70,100
Proficiency Elementalist Scepter
Proficiency Elementalist Trident
Proficiency Engineer Harpoon Gun
Proficiency Engineer Rifle
Proficiency Engineer Shield
Proficiency Guardian Mace
Proficiency Guardian Scepter
Proficiency Guardian Shield
Proficiency Guardian Spear
Proficiency Guardian Staff
Proficiency Guardian Sword
Proficiency Guardian Torch
Proficiency Guardian Trident
Proficiency Mesmer Greatsword
Proficiency Mesmer Scepter
Proficiency Mesmer Spear
Proficiency Mesmer Staff
Proficiency Mesmer Torch
Proficiency Mesmer Trident
Proficiency Necromancer Spear
Proficiency Necromancer Staff
Proficiency Necromancer Trident
Proficiency Necromancer Warhorn
Proficiency Ranger Greatsword
Proficiency Ranger Harpoon
Proficiency Ranger Speargun
Proficiency Ranger Torch
Proficiency Ranger Warhorn
Proficiency Thief Harpoon Gun
Proficiency Thief Spear
Proficiency Warrior Greatsword
Proficiency Warrior Hammer
Proficiency Warrior Harpoon Gun
Proficiency Warrior Mace
Proficiency Warrior Pistol
Proficiency Warrior Rifle
Proficiency Warrior Shield
Proficiency Warrior Spear
Proficiency Warrior Sword
Proficiency Warrior Warhorn
Trait Condition Duration Incoming
@kfJ2D
Mini Pet Arctic Fox
Mini Pet Dolyak Calf
Mini Pet Fawn
Mini Pet Puppy
@kkY8x
Dungeon Estate Bandit Bomb
Dungeon Estate Bandit Mace
Dungeon Estate Bandit Rifle
Dungeon Estate Bandit Shield
Dungeon Estate Bandit Sword
Dungeon Estate Ministry Greatsword
Dungeon Estate Ministry Mace
Dungeon Estate Ministry Shield
Dungeon Estate Ministry Staff
Dungeon Estate Ministry Sword
Dungeon Estate Separatist Dagger
Dungeon Estate Separatist Rifle
Dungeon Estate Separatist Staff
Dungeon Estate Separatist Sword
@koz+l
C3 Q1 Charr
C3 Q3 Charr
C3 Q5 Charr
C3 Q7 Charr
@ks8ad
AudioDef
@ktQEt
Dye Electro Blue
Dye Electro Lemon
Dye Electro Lime
Dye Electro Peach
Dye Electro Pink
Dye Electro Purple
@kv4i+
Cave 01
Cave 02
Cave Ice 01
@kzkev
DEPRECATED
@l2/Hi
UNUSED
@l5FUY
Duplicate Skill 	1	1-3
@lAGe9
Location Camera 	1	1-16
@lFuLo
Skin Revenant Heavy Boots
Skin Revenant Heavy Coat
Skin Revenant Heavy Gloves
Skin Revenant Heavy Helm
Skin Revenant Heavy Legs
Skin Revenant Heavy Shoulder
@lHeT4
JadeBotSkin MTX Cuddly Cat
JadeBotSkin MTX Cute Ghost
JadeBotSkin MTX Fairy
JadeBotSkin MTX Roundtail Dragon
@lJDv2
Camera 	2	1-4
Location Camera 	2	1-4
@lK3Gj
Mini Pet Lunar Tiger
@lKi09
Skin MTX Zodiac Heavy Boots
Skin MTX Zodiac Heavy Coat
Skin MTX Zodiac Heavy Gloves
Skin MTX Zodiac Heavy Leggings
Skin MTX Zodiac Heavy Shoulders
Skin MTX Zodiac Light Boots
Skin MTX Zodiac Light Coat
Skin MTX Zodiac Light Gloves
Skin MTX Zodiac Light Leggings
Skin MTX Zodiac Light Shoulders
Skin MTX Zodiac Medium Boots
Skin MTX Zodiac Medium Coat
Skin MTX Zodiac Medium Gloves
Skin MTX Zodiac Medium Helm
Skin MTX Zodiac Medium Leggings
Skin MTX Zodiac Medium Shoulders
@lOhk8
Effect MTX Chair Desert King Throne
Effect MTX Chair Festive Harvest
Effect MTX Chair Night Watch Stool
@lPR4D
Item Mini Anise
Item Mini Dagonet
Item Mini Guardian of Secrets
Item Mini Lazarus
Item Mini Livia
Mini Anise
Mini Dagonet
Mini Guardian of Secrets
Mini Lazarus
Mini Livia
@lRShS
Forged Officer Death Blow
@lSIId
Branded Awakened Mummy Intelligence
@lVaOF
Mini Pet Wintersday Golem
Mini Pet Wintersday Snowman
@lX86U
Cave 01
@lZa+l
QA Buff Transform
QA Condition Transform
Transform Devil Dog
@lZzKT
Skill Jungle Army Glider Bomb
@ldTs0
Vision of Axe
Vision of Focus
Vision of Greatsword
Vision of Hammer
Vision of Longbow
Vision of Mace
Vision of Pistol
Vision of Rifle
Vision of Scepter
Vision of Shield
Vision of Shortbow
Vision of Staff
Vision of Sword
Vision of Torch
Vision of Warhorn
@le3TV
PvP Season 33
@lgBpV
Alpine F	1	0-3,6-7,12-17,30,58-63,84-85
Arctic F	1	0-3
Arid F	1	0-3
Cliff F	1	0-3
Desert F	1	0-3,33,41,50-51,53-54
Forest F	1	0-3
Jade Deep F	1	0-3
Jade F	1	0-3,70-73
Jade Forest F	1	0-3
Jade Ocean F	1	0-3
Jade Sea F	1	0-3
Jewel F	1	0-3
Jungle F	1	0-3
Lava 	1	0-3
Magic F	1	0-3
Ocean F	1	0-3
Plains F	1	0-3
PvP F	1	1,5-9,26-27,32,35,37,39-41,44,46
Regrown F	1	0-3,67-68
Renewed F	1	0-3
Risen F	1	0-3,9-11
River F	1	0-3
Rocky F	1	0-3
Ruins F	1	0-3
Sea F	1	0-3
Shore F	1	0-3
Sky F	1	0-3,76-77
Sulfur F	1	0-3
Upland F	1	0-3
Valley F	1	0-5,26,37-38,40,43-45,57,64-66,79
Wetland F	1	0-3,55-57
Wild F	1	0-3
Infinite F1
WvW F1
WvW F3
@lgdSl
DEPRECATED
@lhSbk
Achievement Skimmer Collection
Progress Skimmer Collection
@ljebc
MapCinematic Achievement Wetland Complex
@lnVLT
NOT USED DELETE ME 	2	2-5
NOT USED DELETE ME
@lnXqi
GliderSkin MTX Glider Fox Spirit
Item MTX Glider Fox Spirit
@loAhc
Lionguard Bow Barrage
Lionguard Bow Shoot
Lionguard Hammer Spin
Lionguard Mace Enfeebling Blow
Lionguard Pistol Caltrops
Lionguard Pistol Shoot
Lionguard Scepter Cleansing Wave
Lionguard Scepter Frost Armor
Lionguard Scepter Geyser
Lionguard Scepter Water Bolt
Lionguard Shield Bash
NPC Staff Lightning Orb
NPC Whirling Defense
Norn Hunter Bow Rapid Fire
Norn Hunter Bow Shoot
Norn Warrior Axe Chop
Norn Warrior Axe Shield Bash
Norn Warrior Cyclone Spear
Norn Warrior Hammer Cyclone Spear
Norn Warrior Hammer Devastating Blow
Norn Warrior Hammer Smash
Norn Warrior Hammer Spin
Priory Bow Barrage
Seraph Bow Barrage
Seraph Sword Healing Burst
Seraph Sword Savage Leap
@loKMb
MapCinematic Achievement Regrown Hawke
@lp3Bn
Achievement Desert General Griffon Expert
Achievement Desert General Griffon Master
@lpVzA
Skin Funerary Weapon Axe
Skin Funerary Weapon Dagger
Skin Funerary Weapon Focus
Skin Funerary Weapon Greatsword
Skin Funerary Weapon Hammer
Skin Funerary Weapon Longbow
Skin Funerary Weapon Mace
Skin Funerary Weapon Pistol
Skin Funerary Weapon Rifle
Skin Funerary Weapon Scepter
Skin Funerary Weapon Shield
Skin Funerary Weapon Shortbow
Skin Funerary Weapon Staff
Skin Funerary Weapon Sword
Skin Funerary Weapon Torch
Skin Funerary Weapon Warhorn
@lqs5Y
Buff Gathering Tool Tier 	1	2-6
@lsjxQ
Cave 01
@lz5Os
Cannon Hits
Capture Pulse
Catapults Killed
Channel Hero
Commune Successes
Door Assaulter
Get Supply
Headquarters Killed
Objective Assaulter
Objective Defender
Objective Neutralizer
Resurrect Lord
Skirmisher
Spend Supply
Trebuchet Hits
Trebuchet Repairs
Trebuchets Destroyed
@lzJRn
MONSTER ONLY Infinite Braham Shield
@m/QD2
PvP Starter Axe
PvP Starter Dagger
PvP Starter Elementalist Staff
PvP Starter Elementalist Trident
PvP Starter Engineer Harpoon Gun
PvP Starter Engineer Rifle
PvP Starter Focus
PvP Starter Greatsword
PvP Starter Guardian Mace
PvP Starter Guardian Shield
PvP Starter Guardian Spear
PvP Starter Guardian Staff
PvP Starter Guardian Trident
PvP Starter Hammer
PvP Starter Harpoon Gun
PvP Starter Mace
PvP Starter Necromancer Axe
PvP Starter Necromancer Focus
PvP Starter Necromancer Scepter
PvP Starter Necromancer Spear
PvP Starter Necromancer Trident
PvP Starter Necromancer Warhorn
PvP Starter Pistol
PvP Starter Ranger Greatsword
PvP Starter Ranger Harpoon Gun
PvP Starter Ranger Spear
PvP Starter Rifle
PvP Starter Scepter
PvP Starter Shield
PvP Starter Spear
PvP Starter Staff
PvP Starter Sword
PvP Starter Thief Dagger
PvP Starter Thief Harpoon Gun
PvP Starter Thief Pistol
PvP Starter Thief Spear
PvP Starter Torch
PvP Starter Trident
PvP Starter Warhorn
PvP Starter Warrior Axe
PvP Starter Warrior Harpoon Gun
PvP Starter Warrior Rifle
PvP Starter Warrior Spear
@m1Cvk
Ranger
@m3/xI
Arid Sandcastle Territory 	2	1-7
@m7Pi8
NavigationLinkDef 	2	2-505
NavigationNodeDef 	2	2-305
NavigationLinkDef
NavigationNodeDef
@m7jqV
Glider Greer
@m9HnB
Cave 01
Cave 02
Cave Skritt 01
@mC9pq
Marker Living World Cinematic Replay
@mIDpX
Dye Dry Silver
Dye Gold Fusion
Dye Golden Sheen
Dye Matriarch Brass
Dye Murky Gray
Dye Vintage Silver
@mIsZA
Glider Ugly Wool
Item MTX Glider Arachnid
Item MTX Glider Beastslayer
Item MTX Glider Bloodstone
Item MTX Glider Bubble
Item MTX Glider Celestial Rooster
Item MTX Glider Classical
Item MTX Glider Crystalline Dragon Wings
Item MTX Glider Cube Matrix
Item MTX Glider Dance Platform
Item MTX Glider Electromagnetic Descender
Item MTX Glider Floral
Item MTX Glider Flying Boar Glider
Item MTX Glider Frostfire
Item MTX Glider Glacial
Item MTX Glider Grasping Phantom
Item MTX Glider Hawk Wings
Item MTX Glider Inquest Overseer
Item MTX Glider Ironclad
Item MTX Glider Macaw Wings
Item MTX Glider Moth Wings
Item MTX Glider Mursaat Wings
Item MTX Glider Necrotic
Item MTX Glider Phoenix
Item MTX Glider Phoenix Kite
Item MTX Glider Roaring Dragon Glider
Item MTX Glider Scaled Dragon Wings
Item MTX Glider Shattered Cathedral
Item MTX Glider Shining Blade
Item MTX Glider Snowflake
Item MTX Glider Soul River
Item MTX Glider Spectral
Item MTX Glider Sunspear
Item MTX Glider Super Adventure
Item MTX Glider Timekeeper
Item MTX Glider Wandering Cloud
Item MTX Glider Whale Spirit
Item MTX Glider White Mantle
Item MTX Glider Zephyrite Paraglider
@mK+7e
Heirloom Adjuster
Heirloom Axe
Heirloom Dagger
Heirloom Focus
Heirloom Greatsword
Heirloom Hammer
Heirloom Harpoon
Heirloom Longbow
Heirloom Mace
Heirloom Pistol
Heirloom Rifle
Heirloom Scepter
Heirloom Shield
Heirloom Shortbow
Heirloom Speargun
Heirloom Staff
Heirloom Sword
Heirloom Torch
Heirloom Trident
Heirloom Warhorn
@mLW7b
AchievementCategory Bonus Event PvP Rush
@mNczo
AchievementCategory Jungle
AchievementCategory Jungle Army Dragon's Stand
AchievementCategory Jungle Fleet Verdant Brink
AchievementCategory Jungle Gold Auric Basin
AchievementCategory Jungle Roots Tangled Depths
@mRo1M
Mesmer Elite Morph Moa
@mVdQZ
Affinity Video Team 	1	1-3
Affinity Test
Mini Pet
@mXfXK
AchievementCategory Bonus Event April Fools
@mZGyo
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@mZODh
Ooze Steam
@mbsBB
Mordrem Vinetooth Maul
Mordrem Vinetooth Stab
@mhPty
Deprecated Item 	3	1-12
@mnSyb
Dye Exclusive Dry Silver
Dye Exclusive Gold Fusion
Dye Exclusive Golden Sheen
Dye Exclusive Matriarch Brass
Dye Exclusive Murky Gray
Dye Exclusive Vintage Silver
@mpS4r
Achievement Title Champion of Orr
Achievement Title Lightbringer
Achievement Title Magister
Achievement Title This is my story
Achievement Title Warmaster
Progress Title Champion of Orr
Progress Title Lightbringer
Progress Title Magister
Progress Title This is my story
Progress Title Warmaster
Title Champion of Orr
Title Lightbringer
Title Magister
Title This is my story
Title Warmaster
@mz2rr
PvP Season 12
@n+WMn
Blood Fiend Toggle
Shadow Fiend Toggle
@n/Dyl
Dye Core Ice
Dye Eternal Ice
Dye Frostbite Blue
Dye Frostbite Green
Dye Frozen Scales
Dye Permafrost
@n0aq1
Bundle Dungeon Furnace Dredge Ore
Bundle Dungeon Furnace Glowing Rock
Bundle Dungeon Furnace Rock
@n22Li
MONSTER ONLY Drake Reef Unarmed
MONSTER ONLY Drake Reef Unarmed Champion
MONSTER ONLY Drake Reef Unarmed Veteran
@n4Gmx
Skin Desert Forged Bow
Skin Desert Forged Dagger
Skin Desert Forged Greatsword
Skin Desert Forged Hammer
Skin Desert Forged Staff
@n9p5g
Buff Infinite Sunspear Chaos Armor
Infinite Sunspear Chaos Armor
Infinite Sunspear Eruption
Infinite Sunspear Greatsword Spin
Infinite Sunspear Shield Bash
Infinite Sunspear Shout
MONSTER ONLY Infinite Sunspear Greatsword
MONSTER ONLY Infinite Sunspear Shield
@n9wfc
Progress Achievement Dragon Bash Zhaitaffy
@nA/Z+
NavigationLinkDef 	2	2-228
NavigationNodeDef 	2	2-5,7-144
NavigationLinkDef
NavigationNodeDef
@nBMVK
Shirt Swimsuit 	2	1-3
@nFHWn
Alpine Eye
Alpine Eye Old
@nJ6Jf
Skin MTX Fishing Rod Toy Duck
@nKQ/Z
Proficiency Warrior Dagger
Proficiency Warrior Harpoon
Proficiency Warrior Pistol
Proficiency Warrior Staff
Proficiency Warrior Torch
@nOoP1
Cave 01
@nPRRf
MONSTER ONLY Peacemaker Scepter
MONSTER ONLY Peacemaker Scepter Trident
MONSTER ONLY Peacemaker Staff
@nPWpO
Ranger Pet Bee
Ranger Pet Warclaw
@nPnf6
DELETE ME 02
DELETE ME 03
@nQD+U
Magic Coast
Magic Convergence Squad
Magic Depths
Magic Forest
Magic Ritual
@nQJlf
Hologram Effect
@nW5lQ
Skill Finisher Avatar of Death
Skill Finisher Chickenado
Skill Finisher Choya
Skill Finisher Cow
Skill Finisher Giant
Skill Finisher Gift
Skill Finisher Golem
Skill Finisher Grave
Skill Finisher Guild
Skill Finisher Guild Flag
Skill Finisher Honor Guard
Skill Finisher Jungle Wurm
Skill Finisher Llama
Skill Finisher Mad King
Skill Finisher Martial
Skill Finisher Megalaser
Skill Finisher Minstrel
Skill Finisher Mystical Dragon
Skill Finisher Pact Fleet
Skill Finisher Rainbow Unicorn
Skill Finisher Rank Bear
Skill Finisher Rank Deer
Skill Finisher Rank Dolyak
Skill Finisher Rank Dragon
Skill Finisher Rank Phoenix
Skill Finisher Rank Rabbit
Skill Finisher Rank Shark
Skill Finisher Rank Tiger
Skill Finisher Rank Wolf
Skill Finisher Realm Portal Spike
Skill Finisher Sandshark
Skill Finisher Scarecrow
Skill Finisher Snow Globe
Skill Finisher Snowman
Skill Finisher Spectre
Skill Finisher Thornroot
Skill Finisher WTS Bronze
Skill Finisher WTS Gold
Skill Finisher WTS Silver
Skill Finisher Wizard
@nYWex
Buff Griffon Mount
Buff Griffon Mount Transform
Griffon Mount Dismount
Griffon Mount Transform
@ncGQV
Leyline Source 	2	1-3
@ndW7T
Skin Human Brown 	1	1-2,4
Skin Human Dark 	1	1-5
Skin Human Light 	1	1-16
Dye
Dye Abyss
Dye Adobe
Dye Adobe Sunset
Dye Afternoon
Dye Amber
Dye Ancient Silver
Dye Antique Bronze
Dye Antique Gold
Dye Antique Olive
Dye Apricot
Dye Aqua Tint
Dye Arrogance
Dye Ash
Dye Autumn
Dye Autumn Sky
Dye Avocado
Dye Banana
Dye Beige
Dye Black
Dye Black Cherry
Dye Blood
Dye Blue Ice
Dye Blue Rose
Dye Blue Shade
Dye Blue Sky
Dye Blue Tint
Dye Blueberry
Dye Blurple
Dye Blush
Dye Bold
Dye Brandywine
Dye Brass
Dye Breeze
Dye Brick
Dye Bronze
Dye Brook
Dye Burgundy
Dye Burnished Steel
Dye Butter
Dye Buttercream
Dye Butterscotch
Dye Calfskin
Dye Camel
Dye Cantaloupe
Dye Caramel
Dye Cashmere
Dye Celery
Dye Celestial
Dye Ceylon
Dye Chalk
Dye Chalkboard
Dye Charcoal
Dye Cherry
Dye Chestnut
Dye Chocolate
Dye Cinnamon
Dye Citrus
Dye Citrus Breeze
Dye Citrus Ice
Dye Clay
Dye Clove
Dye Cobalt
Dye Cocoa
Dye Copper
Dye Copper Penny
Dye Copper Pot
Dye Coral
Dye Cornsilk
Dye Cotton Candy
Dye Country Blue
Dye Country Teal
Dye Cream
Dye Cream Shade
Dye Creamsicle
Dye Crisp Mint
Dye Crush
Dye Cucumber
Dye Daffodil
Dye Dapple
Dye Dark Chocolate
Dye Dark Olive
Dye Deep Lilac
Dye Deep Maple
Dye Deep Pine
Dye Deep Teal
Dye Demure
Dye Denim
Dye Dewdrop
Dye Dijon
Dye Dusk
Dye Dusky
Dye Dust
Dye Dusty Grape
Dye Earthen
Dye Ebony
Dye Emerald
Dye Envy
Dye Eucalyptus
Dye Evening
Dye Evening Grass
Dye Evening Red
Dye Evening Wine
Dye Evergreen
Dye Far Mountain
Dye Fern
Dye Fluff
Dye Flush
Dye Fog
Dye Forgiveness
Dye Fresh Green
Dye Freshen
Dye Frost
Dye Frost Breeze
Dye Frosted Sea
Dye Frosting
Dye Fuchsia
Dye Glory
Dye Gold
Dye Grape
Dye Grape Gum
Dye Grape Leaf
Dye Grape Shade
Dye Grapefruit
Dye Grapesicle
Dye Grapevine
Dye Graphite
Dye Grass
Dye Gray
Dye Green
Dye Green Apple
Dye Green Shade
Dye Gunmetal
Dye Harvest Gold
Dye Hazel
Dye Heather
Dye Heirloom
Dye Heliotrope
Dye Hint
Dye Honey
Dye Honey Ice
Dye Honeybutter
Dye Honeysuckle
Dye Hot Pink
Dye Hue Blue
Dye Hue Brown
Dye Hue Green
Dye Hue Orange
Dye Hue Purple
Dye Hue Red
Dye Hue Yellow
Dye Humiliation
Dye Hush
Dye Hydrangea
Dye Icing
Dye Illumination
Dye Indigo
Dye Iris
Dye Iris Blush
Dye Iron
Dye Ivory
Dye Kelly
Dye Key Lime
Dye Khaki
Dye Latte
Dye Lava
Dye Lavender
Dye Lead
Dye Lemon
Dye Lemon Ice
Dye Lemon Shade
Dye Lemon Tint
Dye Lemon Zest
Dye Lemonade
Dye Leprechaun
Dye Lifesblood
Dye Lilac
Dye Lime
Dye Lime Breeze
Dye Lime Ice
Dye Limette
Dye Lipstick
Dye Mahogany
Dye Malt
Dye Marine
Dye Maroon
Dye Material Leather
Dye Material Metal
Dye Matte
Dye Melon
Dye Midday
Dye Midnight Blue
Dye Midnight Fire
Dye Midnight Fuchsia
Dye Midnight Gold
Dye Midnight Green
Dye Midnight Ice
Dye Midnight Olive
Dye Midnight Purple
Dye Midnight Red
Dye Midnight Rose
Dye Midnight Rust
Dye Midnight Sky
Dye Midnight Teal
Dye Midnight Violet
Dye Midnight Yew
Dye Mint
Dye Mint Breeze
Dye Mint Frost
Dye Mint Ice
Dye Mintay
Dye Mischief
Dye Mist
Dye Mithril
Dye Mocha
Dye Mohair
Dye Morning Glory
Dye Morning Sea
Dye Moss
Dye Mountain Sky
Dye Mudmetal
Dye Mullberry
Dye Mushroom
Dye Natural
Dye Nectar
Dye Nickel
Dye Night Air
Dye Night Iris
Dye Night Shade
Dye Nightsong
Dye Ocean
Dye Oil Slick
Dye Old Jeans
Dye Old Nickel
Dye Old Penny
Dye Olive
Dye Olive Ice
Dye Olive Oil
Dye Olive Shade
Dye Olive Silk
Dye Olive Tint
Dye Olive Yew
Dye Orange
Dye Orange Frost
Dye Orange Shade
Dye Orchid
Dye Oxblood
Dye Pale
Dye Papaya
Dye Pastel Blue
Dye Pastel Citrus
Dye Pastel Honey
Dye Pastel Lemon
Dye Pastel Lime
Dye Pastel Mint
Dye Pastel Olive
Dye Pastel Peach
Dye Pastel Pink
Dye Pastel Purple
Dye Pastel Rose
Dye Pastel Sea
Dye Pastel Spring
Dye Pastel Violet
Dye Pastel Wine
Dye Pastel Winter
Dye Patina
Dye Peach
Dye Peach Ice
Dye Peach Sunset
Dye Peach Tint
Dye Peanut Butter
Dye Periwinkle
Dye Persephone
Dye Pewter
Dye Phlox
Dye Pine
Dye Pink
Dye Pink Ice
Dye Pink Tint
Dye Pitch
Dye Plum
Dye Pottery
Dye Pride
Dye Primrose
Dye Pumpkin
Dye Pumpkin Pie
Dye Purple
Dye Purple Breeze
Dye Purple Ice
Dye Purple Tint
Dye Quickstalk
Dye Rawhide
Dye Red
Dye Redemption
Dye Refresh
Dye Regal
Dye Remembrance
Dye Rich Grape
Dye River
Dye Riverbed
Dye Robin
Dye Root
Dye Rose Breeze
Dye Rose Ice
Dye Rose Shade
Dye Rose Tint
Dye Royal Blue
Dye Royal Purple
Dye Royal Rose
Dye Ruby
Dye Rust
Dye Sage
Dye Salmon
Dye Sand
Dye Sapphire
Dye Scarlet
Dye Scenic
Dye Sea Breeze
Dye Sea Frost
Dye Sea Green
Dye Sea Ice
Dye Seafoam
Dye Set Legendary
Dye Set Midnight
Dye Set Profession Elementalist
Dye Set Profession Engineer
Dye Set Profession Guardian
Dye Set Profession Necromancer
Dye Set Profession Ranger
Dye Set Profession Thief
Dye Set Profession Warrior
Dye Set Starter
Dye Set Vigil
Dye Shale
Dye Sherbert
Dye Shy Blue
Dye Shy Lilac
Dye Shy Peach
Dye Shy Violet
Dye Shylac
Dye Sienna
Dye Silt
Dye Silver
Dye Silver Lead
Dye Sincerity
Dye Sky
Dye Sour
Dye Sour Apple
Dye Spearmint
Dye Spite
Dye Spitfire
Dye Sprig
Dye Spring
Dye Spring Breeze
Dye Spring Dew
Dye Spring Grass
Dye Spring Ice
Dye Spring Leaf
Dye Spring Moss
Dye Spring Tide
Dye Sprout
Dye Spruce
Dye Squash
Dye Starry Night
Dye Steel
Dye Stem
Dye Stone
Dye Strawberry
Dye Strawberry Breeze
Dye Strawberry Cream
Dye Stream
Dye Summer Grass
Dye Summer Sky
Dye Summer Thistle
Dye Sunrise Breeze
Dye Sunset
Dye Swamp Grass
Dye Tang
Dye Tangerine
Dye Tarnish
Dye Tarnished Silver
Dye Tarnished Steel
Dye Taro
Dye Taupe
Dye Tea Jeans
Dye Tea Shade
Dye Teal
Dye Terracotta
Dye Thistle
Dye Truffle
Dye Tulip
Dye Tungsten
Dye Turquoise
Dye Umber
Dye Veronica
Dye Violet
Dye Violet Breeze
Dye Violet Ice
Dye Violet Tint
Dye Viridian
Dye Walnut
Dye Warmth
Dye Wasabi
Dye Wheat
Dye Whisper
Dye White
Dye White Gold
Dye Wine
Dye Wine Breeze
Dye Wine Ice
Dye Wine Shade
Dye Winter Breeze
Dye Winter Frost
Dye Winter Ice
Dye Winter Sky
Dye Wintergreen
Dye Wintermint
Dye Wrath
Dye Zest
Eye Charr Black
Eye Charr Blue Green
Eye Charr Green Mist
Eye Charr Grey
Eye Charr Orange
Eye Charr Pink
Eye Charr Purple
Eye Charr Red
Eye Charr White
Eye Charr Yellow
Eye Color Asura
Eye Color Charr
Eye Color Human
Eye Color Norn
Eye Color Sylvari
Eye Human Blue
Eye Human Blue Blueberry
Eye Human Blue Robin
Eye Human Blue Sky
Eye Human Brown
Eye Human Dark
Eye Human Green
Eye Human Turquoise
Eye Human Violet
Eye Sylvari Amber
Eye Sylvari Black
Eye Sylvari Blue Blueberry
Eye Sylvari Blue Robin
Eye Sylvari Blue Sky
Eye Sylvari Bluebell
Eye Sylvari Buttercup
Eye Sylvari Charcoal
Eye Sylvari Dahlia
Eye Sylvari Frost
Eye Sylvari Ice
Eye Sylvari Iris
Eye Sylvari Leaf
Eye Sylvari Lilac
Eye Sylvari Maple
Eye Sylvari Mint
Eye Sylvari Oak
Eye Sylvari Orchid
Eye Sylvari Pale Sky
Eye Sylvari Pale Thistle
Eye Sylvari Peach
Eye Sylvari Pine
Eye Sylvari Pink
Eye Sylvari Purple
Eye Sylvari Red
Eye Sylvari River
Eye Sylvari Riverstone
Eye Sylvari Rose
Eye Sylvari Rosette
Eye Sylvari Sapphire
Eye Sylvari Shade
Eye Sylvari Spring
Eye Sylvari Summer
Eye Sylvari Sun
Eye Sylvari Sunrise
Eye Sylvari Teal
Eye Sylvari Walnut
Eye Sylvari Wintergreen
Eye Sylvari Wisteria
Female Skin Asura
Female Skin Charr
Female Skin Norn
Female Skin Sylvari
Hair Human
Hair Human Aqua
Hair Human Azure Night
Hair Human Black
Hair Human Black Sea
Hair Human Blond Amber
Hair Human Blond Flaxen
Hair Human Blond Honey
Hair Human Blond Mousy
Hair Human Blond Platinum
Hair Human Blue Sky
Hair Human Blueberry
Hair Human Brown
Hair Human Brown Chocolate
Hair Human Bubblegum Pink
Hair Human Burgundy
Hair Human Cotton Candy
Hair Human Darkness
Hair Human Deep Turquoise
Hair Human Gray
Hair Human Grenadine
Hair Human Hot Pink
Hair Human Hot Purple
Hair Human Jet Violet
Hair Human Key Lime
Hair Human Lily
Hair Human Lime Breeze
Hair Human Maroon
Hair Human Midnight Violet
Hair Human Night Burgundy
Hair Human Night Jade
Hair Human Night Purple
Hair Human Night Red
Hair Human Purple
Hair Human Red
Hair Human Shamrock
Hair Human Silver
Hair Human Spring Dew
Hair Human Starter
Hair Human Taffy
Hair Human Thistle
Hair Human Turquoise
Hair Human Winter Ice
Hair Human Yellow
Hair Human Yellow Lemon
Hair Sylvari Aqua
Hair Sylvari Azure Night
Hair Sylvari Black
Hair Sylvari Black Sea
Hair Sylvari Blue
Hair Sylvari Blue White
Hair Sylvari Blueberry
Hair Sylvari Brown
Hair Sylvari Clear Sky
Hair Sylvari Coffee
Hair Sylvari Crimson
Hair Sylvari Darkness
Hair Sylvari Deep Turquoise
Hair Sylvari Gray
Hair Sylvari Green
Hair Sylvari Lemon
Hair Sylvari Light Green
Hair Sylvari Male Brown
Hair Sylvari Male Fall
Hair Sylvari Male Fall Orange
Hair Sylvari Male Fall Red
Hair Sylvari Male Fall Squash
Hair Sylvari Male Green
Hair Sylvari Male Green Yellow
Hair Sylvari Male Olive
Hair Sylvari Male Plum
Hair Sylvari Male Sea Blue
Hair Sylvari Olive Green
Hair Sylvari Orange
Hair Sylvari Peach
Hair Sylvari Periwinkle
Hair Sylvari Pink
Hair Sylvari Red
Hair Sylvari Rusty Fall
Hair Sylvari Spring Dew
Hair Sylvari Thistle
Hair Sylvari Turquoise
Hair Sylvari Violet
Hair Sylvari White
Male Hair Charr
Male Skin Asura
Male Skin Charr
Male Skin Sylvari
Reticle Set
Skin Asura Albino
Skin Asura Black
Skin Asura Blue
Skin Asura Brown
Skin Asura Caramel
Skin Asura Chocolate
Skin Asura Cream
Skin Asura Dark Brown
Skin Asura Dark Chocolate
Skin Asura Green
Skin Asura Light Cream
Skin Asura Pink
Skin Asura Toffee
Skin Asura White
Skin Charr Black
Skin Charr Blue Gray
Skin Charr Bobcat
Skin Charr Bobcat Dark
Skin Charr Burnt Toast
Skin Charr Chocolate
Skin Charr Coffee
Skin Charr Foofoo
Skin Charr Grey Wolf
Skin Charr Pale
Skin Charr Panther Black
Skin Charr Red Brown
Skin Charr Sienna
Skin Charr Snow White
Skin Charr Tiger Orange
Skin Charr Very Dark
Skin Charr White
Skin Charr Yellow
Skin Human
Skin Human Medium Dark
Skin Human Pale
Skin Human Pale 1
Skin Human Pale 3
Skin Norn
Skin Norn Black
Skin Norn Brown
Skin Norn Pink
Skin Norn Tattoo Blue
Skin Norn Tattoo Brown
Skin Norn Tattoo Dark Blue
Skin Norn Tattoo Dark Purple
Skin Norn Tattoo Dark Red
Skin Norn Tattoo Darker Red
Skin Norn Tattoo Green
Skin Norn Tattoo Mud
Skin Norn Tattoo Traditional
Skin Norn Tattoo Turquoise
Skin Norn Tattoo White
Skin Norn Tattoo Yellow
Skin Norn White
Skin Sylvari Amber
Skin Sylvari Apple
Skin Sylvari Ashen
Skin Sylvari Banana
Skin Sylvari Beach
Skin Sylvari Birch
Skin Sylvari Black Cherry
Skin Sylvari Blackberry
Skin Sylvari Blackstone
Skin Sylvari Blue Rose
Skin Sylvari Bluebell
Skin Sylvari Blueberry
Skin Sylvari Bright Rose
Skin Sylvari Burl
Skin Sylvari Buttercup
Skin Sylvari Chalk
Skin Sylvari Charcoal
Skin Sylvari Cherry
Skin Sylvari Chill
Skin Sylvari Chilled Sea
Skin Sylvari Clay
Skin Sylvari Cool Teal
Skin Sylvari Dark Olive
Skin Sylvari Darkwood
Skin Sylvari Driftwood
Skin Sylvari Dusk
Skin Sylvari Dusky Green
Skin Sylvari Dusky Teal
Skin Sylvari Eggplant
Skin Sylvari Elm
Skin Sylvari Evening Sea
Skin Sylvari Evergreen
Skin Sylvari Forest Green
Skin Sylvari Fresh Mint
Skin Sylvari Frost
Skin Sylvari Frosted Sea
Skin Sylvari Frosted Teal
Skin Sylvari Gilding
Skin Sylvari Glacier
Skin Sylvari Grape
Skin Sylvari Grape Gum
Skin Sylvari Green Olive
Skin Sylvari Honey
Skin Sylvari Jade
Skin Sylvari Lemon
Skin Sylvari Lichen
Skin Sylvari Light Lichen
Skin Sylvari Lilac
Skin Sylvari Lily
Skin Sylvari Male Butternut
Skin Sylvari Male Dark Green
Skin Sylvari Male Mustard
Skin Sylvari Male Pea
Skin Sylvari Male Waxbean
Skin Sylvari Mandarin Orange
Skin Sylvari Marionberry
Skin Sylvari Midnight Sea
Skin Sylvari Midnight Sky
Skin Sylvari Mohogany
Skin Sylvari Night
Skin Sylvari Nightshade
Skin Sylvari Nightwood
Skin Sylvari Oak
Skin Sylvari Olive
Skin Sylvari Orange
Skin Sylvari Orange Cream
Skin Sylvari Pale Pink
Skin Sylvari Pale Rose
Skin Sylvari Pattern Beech
Skin Sylvari Pattern Birch
Skin Sylvari Pattern Black Maple
Skin Sylvari Pattern Black Rose
Skin Sylvari Pattern Blackberry
Skin Sylvari Pattern Blackleaf
Skin Sylvari Pattern Blue
Skin Sylvari Pattern Buttercup
Skin Sylvari Pattern Charcoal
Skin Sylvari Pattern Cherry
Skin Sylvari Pattern Chestnut
Skin Sylvari Pattern Clay
Skin Sylvari Pattern Dark Blue
Skin Sylvari Pattern Dark Gold
Skin Sylvari Pattern Dark Maple
Skin Sylvari Pattern Dark Oak
Skin Sylvari Pattern Dark Pine
Skin Sylvari Pattern Dark Teal
Skin Sylvari Pattern Dust
Skin Sylvari Pattern Dusty Rose
Skin Sylvari Pattern Dusty Sage
Skin Sylvari Pattern Dusty Teal
Skin Sylvari Pattern Eggplant
Skin Sylvari Pattern Eucalyptus
Skin Sylvari Pattern Gold
Skin Sylvari Pattern Granite
Skin Sylvari Pattern Grass
Skin Sylvari Pattern Indigo
Skin Sylvari Pattern Lichen
Skin Sylvari Pattern Light Pine
Skin Sylvari Pattern Light Pink
Skin Sylvari Pattern Light Teal
Skin Sylvari Pattern Mahogany
Skin Sylvari Pattern Maple
Skin Sylvari Pattern Mint
Skin Sylvari Pattern Moss
Skin Sylvari Pattern Mushroom
Skin Sylvari Pattern Nightshade
Skin Sylvari Pattern Nutmeg
Skin Sylvari Pattern Oak
Skin Sylvari Pattern Olive
Skin Sylvari Pattern Orange
Skin Sylvari Pattern Pale Pink
Skin Sylvari Pattern Peach
Skin Sylvari Pattern Pecan
Skin Sylvari Pattern Pine
Skin Sylvari Pattern Pink
Skin Sylvari Pattern Plum
Skin Sylvari Pattern Purple
Skin Sylvari Pattern Red
Skin Sylvari Pattern Rose
Skin Sylvari Pattern Salmon
Skin Sylvari Pattern Slate
Skin Sylvari Pattern Spring
Skin Sylvari Pattern Sunset
Skin Sylvari Pattern Teal
Skin Sylvari Pattern Tulip
Skin Sylvari Pattern Ultramarine
Skin Sylvari Pattern Violet
Skin Sylvari Pattern Walnut
Skin Sylvari Pattern White
Skin Sylvari Pattern Yew
Skin Sylvari Periwinkle
Skin Sylvari Phoenix Red
Skin Sylvari Pine
Skin Sylvari Pink
Skin Sylvari Plum
Skin Sylvari Raspberry
Skin Sylvari Red Rose
Skin Sylvari Riverbed
Skin Sylvari Rose
Skin Sylvari Sage
Skin Sylvari Sand
Skin Sylvari Sandlewood
Skin Sylvari Sandstone
Skin Sylvari Sea Breeze
Skin Sylvari Shale
Skin Sylvari Shy Rose
Skin Sylvari Silt
Skin Sylvari Sky
Skin Sylvari Snapdragon
Skin Sylvari Spring Green
Skin Sylvari Succulent
Skin Sylvari Summer Green
Skin Sylvari Sunrise
Skin Sylvari Sunwood
Skin Sylvari Tea
Skin Sylvari Teal Shade
Skin Sylvari Violet
Skin Sylvari Walnut
Skin Sylvari Wheat
Skin Sylvari Winter Sea
@nfWgz
Hub Quaggan Beigarth
@nidwt
Bandit Bomb
Bandit Dagger
Bandit Hammer
Bandit Mace
Bandit Pistol
Bandit Poisoner Speargun
Bandit Rifle
Bandit Rifleman Speargun
Bandit Saboteur Keg
Bandit Scout Speargun
Bandit Shield
Bandit Sword
Centaur Catapult
Centaur Polearm
Centaur Staff
Centaur Sword
Centaur War Beast Unarmed
Dredge Mace
Dredge Rifle
Dredge Shield
Dredge Staff
Dredge Suit
Dredge Sword
Dredge Unarmed
Flame Legion Axe
Flame Legion Bow
Flame Legion Dagger
Flame Legion Flamethrower
Flame Legion Greatsword
Flame Legion Shield
Flame Legion Sword
Giant Club
Giant Unarmed
Golem Hazmat
Golem Unarmed
Golem Unarmed Ranged
Grawl Axe
Grawl Bow
Grawl Club
Grawl Shield
Grawl Staff
Grawl Sword
Harpy Bow
Harpy Shield
Harpy Sword
Harpy Sword Matriarch
Harpy Unarmed
Hylek Blowdart
Hylek Net
Hylek Net Harpoon
Hylek Unarmed
Inquest Bomb
Inquest Dagger
Inquest Focus
Inquest Hammer
Inquest Mace
Inquest Pistol
Inquest Rifle
Inquest Shield
Inquest Sword
Inquest Unarmed Ranged
Inquest Wrench
Inquest Wrench Harpoon
Jotun Axe
Jotun Greatsword
Jotun Sword
Jotun Unarmed
Kodan Hammer
Kodan Rifle
Krait Dagger
Krait Focus
Krait Javelin
Krait Sword
Krytan Axe
Krytan Staff
Krytan Sword
Largos Harpoon
Largos Unarmed
Nightmare Court Axe
Nightmare Court Dagger
Nightmare Court Greatsword
Nightmare Court Longbow
Nightmare Court Mace
Nightmare Court Scepter
Nightmare Court Shield
Nightmare Court Shortbow
Nightmare Court Staff
Nightmare Court Sword
Nightmare Court Torch
Nightmare Court Warhorn
Ogre Banner
Ogre Club
Ogre Unarmed
Ogre Unarmed Ranged
Pirate Booze
Pirate Dagger
Pirate Hammer
Pirate Mace
Pirate Pistol
Pirate Rifle
Pirate Sword
Quaggan Unarmed
Skritt Bottle
Skritt Crate
Skritt Dagger
Skritt Rifle
Skritt Sword
Skritt Unarmed
Svanir Axe
Svanir Bow
Svanir Greatsword
Svanir Hammer
Svanir Staff
Toxic Krait Javelin
Toxic Krait Sword
@njUWk
Dye Anguish
Dye Gloom
Dye Predation
Dye Savage
Dye Torment
Dye World Ender
@njqgG
Achievement Lunar New Year Envelope Daily
Achievement Lunar New Year Firecracker Daily
@noh3f
DELETE ME
@nr6za
Reward Track Alpine
Reward Track Arid
Reward Track Catacombs
Reward Track Dragon
Reward Track Jungle
Reward Track Regrown
Reward Track Shaman
Reward Track Wetland
@nsJuM
Forged War Mage Intelligence
Unlurk Forged War Mage
@nu+ym
Buff REPLACE 	2	4-8
Skill REPLACE 	2	4-8
REPLACE 01
REPLACE 02
@nwSsb
Buff Passive Oakheart
@nxLH4
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@nyS9w
Mini Pet Toxic Krait
@nyawy
Title Titan Terminus
@o+LOy
UNUSED
@o+bYb
Cave 	2	1,3-4
@o+vUM
Cave 01
Cave Ice 01
@o3zb6
TEST WvW Guard Basic Dagger
TEST WvW Guard Basic Focus
TEST WvW Guard Basic Hammer
TEST WvW Guard Basic Longbow
TEST WvW Guard Basic Mace
TEST WvW Guard Basic Pistol
TEST WvW Guard Basic Rifle
TEST WvW Guard Basic Scepter
TEST WvW Guard Basic Shield
TEST WvW Guard Basic Staff
TEST WvW Guard Basic Sword
TEST WvW Guard Basic Warhorn
WvW Guard Basic Axe
WvW Guard Basic Dagger
WvW Guard Basic Focus
WvW Guard Basic Greatsword
WvW Guard Basic Hammer
WvW Guard Basic Longbow
WvW Guard Basic Mace
WvW Guard Basic Pistol
WvW Guard Basic Rifle
WvW Guard Basic Scepter
WvW Guard Basic Shield
WvW Guard Basic Shortbow
WvW Guard Basic Staff
WvW Guard Basic Sword
WvW Guard Basic Torch
WvW Guard Basic Warhorn
@o62nY
Iboga Sprout Intelligence
Summoned Iboga Sprout
@o6Nnr
GliderSkin MTX Glider Nightspeaker Wings
Item MTX Glider Nightspeaker Wings
@o7hGp
GliderSkin MTX Glider Super Cloud
Item MTX Glider Super Cloud
@o8zsy
Recipe Perpetual Energy Coil
Trophy Perpetual Energy Coil
Trophy Proximity Test Fungus
Trophy Proximity Test Goemm
Trophy Proximity Test Megadestroyer
Trophy Proximity Test Tequatl
Trophy Thaumanova Anomaly Spark
@oAc1z
Sky Spire 	1	0-3
@oEN57
Placeholder Tonic 	1	1-5
CT Heavy Boots
CT Heavy Coat
CT Heavy Gloves
CT Heavy Helm
CT Heavy Leggings
CT Heavy Shoulders
CT Light Boots
CT Light Coat
CT Light Gloves
CT Light Helm
CT Light Leggings
CT Light Shoulders
CT Medium Boots
CT Medium Coat
CT Medium Gloves
CT Medium Helm
CT Medium Leggings
CT Medium Shoulders
Clothing Executioner Leggings
Clothing Placeholder Boots
Clothing Placeholder Coat
Clothing Placeholder Gloves
Clothing Placeholder Leggings
Unused Heavy Boots
Unused Heavy Coat
Unused Heavy Gloves
Unused Heavy Helm
Unused Heavy Leggings
Unused Heavy Shoulders
Unused Light Boots
Unused Light Coat
Unused Light Gloves
Unused Light Helm
Unused Light Leggings
Unused Light Shoulders
Unused Medium Boots
Unused Medium Coat
Unused Medium Gloves
Unused Medium Helm
Unused Medium Leggings
Unused Medium Shoulders
@oFeJm
Loot Bag
Treasure Map
@oJn3S
Lurk Sand Eel
Unlurk Sand Eel
@oOQjq
Bundle Ettin Club Smash
@oPpem
Skin PvP Starter Axe
Skin PvP Starter Dagger
Skin PvP Starter Focus
Skin PvP Starter Greatsword
Skin PvP Starter Hammer
Skin PvP Starter Harpoon Gun
Skin PvP Starter Pistol
Skin PvP Starter Rifle
Skin PvP Starter Scepter
Skin PvP Starter Spear
Skin PvP Starter Staff
Skin PvP Starter Sword
Skin PvP Starter Torch
Skin PvP Starter Trident
Skin PvP Starter Warhorn
@oQRtD
Spotted Hyena Intelligence
Unlurk Spotted Hyena
@oSNXU
Cave 	2	1-4
Cave Skritt 01
@oWlf8
Summoned Branded Dragon Devourer
@oZ9je
Desert Beetle Roller 	2	1-3
Desert Beetle Lunge
Desert Beetle Sprayer
@ohOvj
Bundle Pirate Bucket
Bundle Pirate Powder Keg
Bundle Quaggan Spear
@ohy7B
Torch 	2	1-3
@ok/70
Guild Race Glacier Dart
Guild Race Glacier Dart End
@oujD8
Reward Track Jungle Bloodstone
@ovnJb
Transform Desert Unarmed
@ozBOH
Well of Acceleration
Well of Deceleration
@ozYjm
Recipe Rifle Precursor T	1	1-3
Trophy Aetherblade Power
Trophy Assassinate Cinderspire
Trophy Assassinate Draithor
Trophy Assassinate Dredge Commissar
Trophy Assassinate Frainn
Trophy Assassinate Infinity Coil
Trophy Assassinate Krait Witch
Trophy Assassinate Otyugh
Trophy Assassinate Stravig
Trophy Assassinate Svanir Shaman
Trophy Assassinate Taidha
Trophy Assassinate Ulgoth
Trophy Assassinate Victurus
Trophy Assassinate Wiley
Trophy Decrypted Weapons Research
Trophy Dredge Sniper
Trophy Dredge Weapon
Trophy Flame Legion Disguise
Trophy Nightmare Court Disguise
Trophy Pact Sniper Rifle
Trophy Scarlet Notes
Trophy Scarlet Prototype
Trophy Separatist Disguise
Trophy Thaumanova Notes
@p03Sz
Recipe Torch Precursor T	1	1-3
Trophy Burn Neighbors
Trophy Burn Pack
Trophy Burn Signal Fires
Trophy Burn Warmth
Trophy Ember
Trophy Ember Burn
@p4AYz
UNUSED
@p72Ka
NavigationLinkDef 	2	2-91
NavigationNodeDef 	2	2-59
NavigationLinkDef
NavigationNodeDef
@pDBar
Dragon - Discharge
Dragon - Recharge
Dragon - Tranquilizer
Dragon - Unload
Dragon - Vital Shot
@pF1Fk
Pirate Steam
@pG7jQ
Mini Exalted Caster
Mini Nuhoch Hammer
Mini Pet Mordrem Husk
Mini Pet Mordrem Troll
Mini Pet Spirit Tiger
@pJhVW
Camp
Caves
Fishing Village
Foothills
Fort Salma
Overlake Haven
@pNB1S
Skin MTX Fishing Rod Golden Dragon
@pOnMb
PR Grawl Death
Skill PR Charr Turret
@pPIdS
WvW Guard
@pPLni
Skin Dungeon Weapon Heavy Boots
Skin Dungeon Weapon Heavy Coat
Skin Dungeon Weapon Heavy Gloves
Skin Dungeon Weapon Heavy Helm
Skin Dungeon Weapon Heavy Leggings
Skin Dungeon Weapon Heavy Shoulders
Skin Dungeon Weapon Medium Boots
Skin Dungeon Weapon Medium Coat
Skin Dungeon Weapon Medium Gloves
Skin Dungeon Weapon Medium Helm
Skin Dungeon Weapon Medium Leggings
Skin Dungeon Weapon Medium Shoulders
@pPgnU
NavigationLinkDef 	2	2-33,35-40,42-43,45,47,49-53,55-56,58,60-65,67-68,70-73,75-80,82-83,85-517
NavigationNodeDef 	2	2-12,14-315
NavigationLinkDef
NavigationNodeDef
@pRUz1
Eye Enameled Blue Orchid
Eye Enameled Brass
Eye Enameled Golden
Eye Enameled Reign
Eye Enameled Rose
Eye Enameled Verdant
@pTpRu
DanceSkill 	1	1-3
Stop Dancing
@pVlsY
Cave 01
@pVwH2
Wood Bridge 	2	1-4
@pgW+3
AchievementCategory Raid General
AchievementCategory Weekly Raids
@pixds
Item MTX Glider Draconic Wings
@plBJF
Jungle Point 	1	210-217
@pm7pC
Skin Exotic Monastery Heavy Boots
Skin Exotic Monastery Heavy Coat
Skin Exotic Monastery Heavy Gloves
Skin Exotic Monastery Heavy Helm
Skin Exotic Monastery Heavy Leggings
Skin Exotic Monastery Heavy Shoulders
Skin Exotic Monastery Light Boots
Skin Exotic Monastery Light Coat
Skin Exotic Monastery Light Gloves
Skin Exotic Monastery Light Helm
Skin Exotic Monastery Light Leggings
Skin Exotic Monastery Light Shoulders
Skin Exotic Monastery Medium Boots
Skin Exotic Monastery Medium Coat
Skin Exotic Monastery Medium Gloves
Skin Exotic Monastery Medium Helm
Skin Exotic Monastery Medium Leggings
Skin Exotic Monastery Medium Shoulders
@pnq1F
Toy MTX Pet Skyscale Skyscale
@ppaLU
Progress WvW Infinite Arrow Cart
Progress WvW Infinite Ballista
Progress WvW Infinite Catapult
Progress WvW Infinite Ram
Progress WvW Infinite Shield Generator
Progress WvW Infinite Siege Golem
Progress WvW Infinite Trebuchet
@pqMRN
Buff Fishing Mastery Tier 	1	1-5
@psqCC
Cave 01
@q+vQb
Material Band Copper
Material Band Gold
Material Band Mithril
Material Band Orichalcum
Material Band Platinum
Material Band Silver
Material Barrel Pistol Darksteel
Material Barrel Pistol Iron
Material Barrel Pistol Mithril
Material Barrel Pistol Orichalcum
Material Barrel Pistol Steel
Material Barrel Rifle Darksteel
Material Barrel Rifle Iron
Material Barrel Rifle Mithril
Material Barrel Rifle Orichalcum
Material Barrel Rifle Steel
Material Blade Axe Darksteel
Material Blade Axe Iron
Material Blade Axe Mithril
Material Blade Axe Orichalcum
Material Blade Axe Steel
Material Blade Dagger Darksteel
Material Blade Dagger Iron
Material Blade Dagger Mithril
Material Blade Dagger Orichalcum
Material Blade Dagger Steel
Material Blade Greatsword Darksteel
Material Blade Greatsword Iron
Material Blade Greatsword Mithril
Material Blade Greatsword Orichalcum
Material Blade Greatsword Steel
Material Blade Sword Darksteel
Material Blade Sword Iron
Material Blade Sword Mithril
Material Blade Sword Orichalcum
Material Blade Sword Steel
Material Chain Copper
Material Chain Gold
Material Chain Mithril
Material Chain Orichalcum
Material Chain Platinum
Material Chain Silver
Material Coarse Boot Upper
Material Coarse Epaulet Panel
Material Coarse Goggle Strap
Material Coarse Longcoat Panel
Material Coarse Shoulderguard Panel
Material Coarse Trouser Panel
Material Cotton Boot Lining
Material Cotton Chestplate Padding
Material Cotton Coat Lining
Material Cotton Coat Panel
Material Cotton Epaulet Padding
Material Cotton Gauntlet Lining
Material Cotton Gloves Padding
Material Cotton Gloves Panel
Material Cotton Goggle Padding
Material Cotton Helm Padding
Material Cotton Helm Strap
Material Cotton Helmet Lining
Material Cotton Longcoat Padding
Material Cotton Pants Lining
Material Cotton Pants Panel
Material Cotton Pauldron Lining
Material Cotton Shoulderguard Padding
Material Cotton Splint Legging Lining
Material Cotton Trouser Padding
Material Damask Boot Lining
Material Damask Chestplate Padding
Material Damask Coat Lining
Material Damask Coat Panel
Material Damask Epaulet Padding
Material Damask Gauntlet Lining
Material Damask Gloves Padding
Material Damask Gloves Panel
Material Damask Helm Padding
Material Damask Helm Strap
Material Damask Helmet Lining
Material Damask Legging Lining
Material Damask Longcoat Padding
Material Damask Pants Lining
Material Damask Pants Panel
Material Damask Pauldron Lining
Material Damask Shoulderguard Padding
Material Damask Trouser Padding
Material Darksteel Boot Casing
Material Darksteel Chestplate Panel
Material Darksteel Gauntlet Plates
Material Darksteel Helmet Casing
Material Darksteel Legging Panel
Material Darksteel Pauldron Casing
Material Elonian Boot Upper
Material Elonian Epaulet Panel
Material Elonian Longcoat Panel
Material Elonian Shoulderguard Panel
Material Elonian Trouser Panel
Material Filigree Copper
Material Filigree Gold
Material Filigree Mithril
Material Filigree Orichalcum
Material Filigree Platinum
Material Filigree Silver
Material Gossamer Boot Lining
Material Gossamer Chestplate Padding
Material Gossamer Coat Lining
Material Gossamer Coat Panel
Material Gossamer Epaulet Padding
Material Gossamer Gauntlet Lining
Material Gossamer Gloves Padding
Material Gossamer Gloves Panel
Material Gossamer Helm Padding
Material Gossamer Helm Strap
Material Gossamer Helmet Lining
Material Gossamer Legging Lining
Material Gossamer Longcoat Padding
Material Gossamer Pants Lining
Material Gossamer Pants Panel
Material Gossamer Pauldron Lining
Material Gossamer Shoulderguard Padding
Material Gossamer Trouser Padding
Material Hardened Boot Upper
Material Hardened Epaulet Panel
Material Hardened Longcoat Panel
Material Hardened Shoulderguard Panel
Material Hardened Trouser Panel
Material Head Hammer Darksteel
Material Head Hammer Iron
Material Head Hammer Mithril
Material Head Hammer Orichalcum
Material Head Hammer Steel
Material Head Mace Darksteel
Material Head Mace Iron
Material Head Mace Mithril
Material Head Mace Orichalcum
Material Head Mace Steel
Material Head Spear Darksteel
Material Head Spear Iron
Material Head Spear Mithril
Material Head Spear Orichalcum
Material Head Spear Steel
Material Head Torch Darksteel
Material Head Torch Iron
Material Head Torch Mithril
Material Head Torch Orichalcum
Material Head Torch Steel
Material Hilt Dagger Darksteel
Material Hilt Dagger Iron
Material Hilt Dagger Mithril
Material Hilt Dagger Orichalcum
Material Hilt Dagger Steel
Material Hilt Greatsword Darksteel
Material Hilt Greatsword Iron
Material Hilt Greatsword Mithril
Material Hilt Greatsword Orichalcum
Material Hilt Greatsword Steel
Material Hilt Sword Darksteel
Material Hilt Sword Iron
Material Hilt Sword Mithril
Material Hilt Sword Orichalcum
Material Hilt Sword Steel
Material Horn Warhorn Darksteel
Material Horn Warhorn Iron
Material Horn Warhorn Mithril
Material Horn Warhorn Orichalcum
Material Horn Warhorn Steel
Material Iron Casque Casing
Material Iron Pauldron Casing
Material Iron Scale Armguard Panel
Material Iron Scale Boot Panel
Material Iron Scale Chest Panel
Material Iron Scale Legging Panel
Material Jute Boot Lining
Material Jute Breeches Lining
Material Jute Breeches Panel
Material Jute Chain Glove Lining
Material Jute Chest Padding
Material Jute Chestguard Padding
Material Jute Epaulet Padding
Material Jute Glove Lining
Material Jute Headpiece Padding
Material Jute Helmet Lining
Material Jute Legging Lining
Material Jute Mask Padding
Material Jute Pauldron Lining
Material Jute Sandal Upper
Material Jute Shoulderguard Padding
Material Jute Tunic Lining
Material Jute Tunic Panel
Material Jute Wristguard Padding
Material Linen Boot Lining
Material Linen Chestplate Padding
Material Linen Coat Lining
Material Linen Coat Panel
Material Linen Epaulet Padding
Material Linen Gauntlet Lining
Material Linen Gloves Padding
Material Linen Gloves Panel
Material Linen Goggle Padding
Material Linen Helm Padding
Material Linen Helm Strap
Material Linen Helmet Lining
Material Linen Legging Lining
Material Linen Longcoat Padding
Material Linen Pants Lining
Material Linen Pants Panel
Material Linen Pauldron Lining
Material Linen Shoulderguard Padding
Material Linen Trouser Padding
Material Mithril Boot Casing
Material Mithril Chestplate Panel
Material Mithril Gauntlet Plates
Material Mithril Helmet Casing
Material Mithril Legging Panel
Material Mithril Pauldron Casing
Material Orichalcum Boot Casing
Material Orichalcum Chestplate Panel
Material Orichalcum Helmet Casing
Material Orichalcum Legging Panel
Material Orichalcum Pauldron Casing
Material Rawhide Boot Upper
Material Rawhide Epaulet Panel
Material Rawhide Mask Strap
Material Rawhide Shoulderguard Panel
Material Rugged Boot Upper
Material Rugged Epaulet Panel
Material Rugged Goggle Strap
Material Rugged Longcoat Panel
Material Rugged Shoulderguard Panel
Material Rugged Trouser Panel
Material Setting Copper
Material Setting Gold
Material Setting Mithril
Material Setting Orichalcum
Material Setting Platinum
Material Setting Silver
Material Shield Backing Bronze
Material Shield Backing Darksteel
Material Shield Backing Deldrimor Steel
Material Shield Backing Iron
Material Shield Backing Mithril
Material Shield Backing Orichalcum
Material Shield Backing Steel
Material Shield Boss Bronze
Material Shield Boss Darksteel
Material Shield Boss Deldrimor Steel
Material Shield Boss Iron
Material Shield Boss Mithril
Material Shield Boss Orichalcum
Material Shield Boss Steel
Material Silk Boot Lining
Material Silk Chestplate Padding
Material Silk Coat Lining
Material Silk Coat Panel
Material Silk Epaulet Padding
Material Silk Gauntlet Lining
Material Silk Gloves Padding
Material Silk Gloves Panel
Material Silk Helm Padding
Material Silk Helm Strap
Material Silk Helmet Lining
Material Silk Legging Lining
Material Silk Longcoat Padding
Material Silk Pants Lining
Material Silk Pants Panel
Material Silk Pauldron Lining
Material Silk Shoulderguard Padding
Material Silk Trouser Padding
Material Thick Boot Upper
Material Thick Epaulet Panel
Material Thick Longcoat Panel
Material Thick Shoulderguard Panel
Material Thick Trouser Panel
Material Thin Epaulet Panel
Material Thin Jerkin Panel
Material Thin Legging Panel
Material Thin Mask Strap
Material Thin Shoulderguard Panel
Material Trident Head Darksteel
Material Trident Head Iron
Material Trident Head Mithril
Material Trident Head Orichalcum
Material Trident Head Steel
Material Trident Shaft Ancient
Material Trident Shaft Elder
Material Trident Shaft Green
Material Trident Shaft Hard
Material Trident Shaft Seasoned
Material Trident Shaft Soft
Material Trident Shaft Spiritwood
Material Wool Armguard Lining
Material Wool Boot Lining
Material Wool Casque Lining
Material Wool Chest Padding
Material Wool Epaulet Padding
Material Wool Footwear Upper
Material Wool Glove Lining
Material Wool Gloves Padding
Material Wool Gloves Panel
Material Wool Headpiece Padding
Material Wool Headpiece Strap
Material Wool Jerkin Padding
Material Wool Legging Lining
Material Wool Legging Padding
Material Wool Mask Panel
Material Wool Pauldron Lining
Material Wool Shoulderguard Padding
Material Wool Trouser Lining
Material Wool Trouser Panel
Material Wool Vestments Lining
Material Wool Vestments Panel
@q0ITx
Jungle Army Golem
@q0Z4Q
Activity Dragon Ball
@q11JR
Buff DEPRECATED 	2	1-7
Effect DEPRECATED 	2	2-6
Effect DEPRECATED
@q1M4l
Item MTX Glider Skeletal Wings
@q4Y7s
Test Lunge 	1	1-8
Buff Fire
Buff Lava
Common Barrel Throw
Common Bucket Drop
Common Bucket Throw Poison
Common Bucket Throw Water
Common Bundle Spider Web Throw
Common Cattle Prod Prod
Common Cow Pie Throw
Common Crate Throw
Common Do Nothing
Common Egg Drake Eat
Common Egg Eat
Common Egg Skale Eat
Common Egg Throw
Common Emote Bow
Common Green Plant Throw
Common Knockback
Common Level Up
Common Plank Spin
Common Plank Throw
Common Poison Pod
Common Resurrect
Common Rock Throw
Test Death Choking
Test Death Fire
Test Death Ice
Test Death Lightning
Test Death Physical
Test Earthquake
Test Jet
Test Staff Earthquake
Test Staff Ice Spike
Test Staff Ice Storm
Test Storm
@q4yk+
SAB Chest Marker
SAB Vendor Marker
@q6hrK
Cave 01
@q95K1
Item Powder Keg
@q9C/h
Glider Skyscale Squadron
@qAF3D
MapCinematic Achievement Wetland Glade
@qBMVv
Fire Djinn Intelligence
Lurk Fire Djinn
Unlurk Fire Djinn
@qDQdy
Marker Four Winds Crown Pavilion
Marker Four Winds Finish Line
Marker Four Winds Treasure Hunt Organizer
Marker Four Winds Vendor Homestead
Marker Four Winds Vendor Tickets
Marker Four Winds Vendor Weapons
Marker Four Winds Vendor Weekly
@qDcmw
Assembly
History
Main
Missions
Portal
Roster
Rytlock
Storage
@qKSQo
AchievementCategory Bonus Event Champion Rush
AchievementCategory Bonus Event Marionette
@qLTBa
Dye Embalm
Dye Sarcophagus
Dye Scourge
Dye Tar
Dye Urn
Dye Vabbian Bronze
@qMhoD
Campfire 	2	1-4
@qQVKj
Mini Pet Belinda
@qRSUX
Griffon Land
Griffon Takeoff
Troll Jungle Unarmed Shout
Troll Snow Shout
@qRaKJ
PvP Season 32
@qXsfT
Buff Mad King Scarecrow
Buff Mad King Scarecrow Attack
Mad King Feast
Mad King Scarecrow
Mad King Scarecrow Attack
Mad King Shield Throw
@qeRWi
Effect Glider Desert King
GliderSkin MTX Glider Desert King
Item MTX Glider Desert King
@qefYn
Match
Season
Wvw
@qg57A
Skill Awakened Mordant Crescent Agonizing Blow
@qgGV1
Campfire 	2	1-4
@qi1qW
Recipe Scepter Precursor T	1	1-3
Trophy Antagonist Captivity
Trophy Blizzard Chill
Trophy Bovine Leadership
Trophy Chaos Trickery
Trophy Chickenado Fickleness
Trophy Colossal Freedom
Trophy Divide and Conquer
Trophy Elemental Enthrallment
Trophy Ember Heat
Trophy Feral Retribution
Trophy Flame Passion
Trophy Fog Damp
Trophy Forbidden Research
Trophy Ghostly Persuasion
Trophy Grawl Befuddlement
Trophy Grawl Devotion
Trophy Grawl Subversion
Trophy Hiding Light
Trophy Hostile Takeover
Trophy Hylek Elucidator
Trophy Ice Bite
Trophy Icy Rime
Trophy Industrial Espionage
Trophy Inquest Security
Trophy Intrusion Incarceration
Trophy Mental Discipline
Trophy Ocean Peace
Trophy Pact Supremacy
Trophy Quaggan Freedom
Trophy Rain Nourishment
Trophy Ritual Captivity
Trophy Sandstorm Grit
Trophy Soothing Mist
Trophy Spark Energy
Trophy Spiritual Fortitude
Trophy Sun Light
Trophy Test Subject Captivity
Trophy Underworld Dominance
Trophy Unethical Test Results
Trophy Wind Force
@ql/Td
Mini Jade Construct
@ql7/p
Dye Gladium
Dye Godless
Dye Searing
Dye Tribune
Dye Warband
@qlgj7
Desert Home Keep East
Desert Home Keep North
Desert Home Keep West
@qnTVu
Cave 01
Cave 02
@qxTAM
Skin Exotic Ancient Canthan Heavy Boots
Skin Exotic Ancient Canthan Heavy Coat
Skin Exotic Ancient Canthan Heavy Gloves
Skin Exotic Ancient Canthan Heavy Helm
Skin Exotic Ancient Canthan Heavy Leggings
Skin Exotic Ancient Canthan Heavy Shoulders
Skin Exotic Ancient Canthan Light Boots
Skin Exotic Ancient Canthan Light Coat
Skin Exotic Ancient Canthan Light Gloves
Skin Exotic Ancient Canthan Light Helm
Skin Exotic Ancient Canthan Light Leggings
Skin Exotic Ancient Canthan Light Shoulders
Skin Exotic Ancient Canthan Medium Boots
Skin Exotic Ancient Canthan Medium Coat
Skin Exotic Ancient Canthan Medium Gloves
Skin Exotic Ancient Canthan Medium Helm
Skin Exotic Ancient Canthan Medium Leggings
Skin Exotic Ancient Canthan Medium Shoulders
@qyLqo
Engineer
@r/c4p
Effect Glider Starlight
Effect Glider Starlight Asura
Effect Glider Starlight Charr
Effect Glider Starlight Norn
@r2a1k
Cave 	2	1-4
Cave Ice 01
@r3r9c
MapCinematic Achievement Alpine Crest
@rAibZ
Mesmer Illusion Defender
Mesmer Illusion Disenchanter
Mesmer Illusion Empathy
Mesmer Illusion Illusionary Axe MH
Mesmer Illusion Illusionary Berserker
Mesmer Illusion Illusionary Lancer
Mesmer Illusion Illusionary Mage
Mesmer Illusion Illusionary Mariner
Mesmer Illusion Illusionary Rogue
Mesmer Illusion Illusionary Sharpshooter
Mesmer Illusion Illusionary Spear
Mesmer Illusion Illusionary Sword
Mesmer Illusion Illusionary Warlock
Mesmer Illusion Illusionary Whaler
Mistfire Wolf Unarmed
Necromancer Blood Fiend
Necromancer Bone Fiend
Necromancer Bone Minion
Necromancer Jagged Horror
Necromancer Shadow Fiend
Necromancer Shambling Horror
Necromancer Unstable Horror
@rAilT
Camera 	2	1-4
Location Camera 	2	1-4
@rBynF
Container Unused 	2	2-12
Container Unused
@rELVi
Skin Dungeon Furnace Heavy Boots
Skin Dungeon Furnace Heavy Coat
Skin Dungeon Furnace Heavy Gloves
Skin Dungeon Furnace Heavy Helm
Skin Dungeon Furnace Heavy Leggings
Skin Dungeon Furnace Heavy Shoulders
Skin Dungeon Furnace Light Boots
Skin Dungeon Furnace Light Coat
Skin Dungeon Furnace Light Gloves
Skin Dungeon Furnace Light Helm
Skin Dungeon Furnace Light Leggings
Skin Dungeon Furnace Light Shoulders
Skin Dungeon Furnace Medium Boots
Skin Dungeon Furnace Medium Coat
Skin Dungeon Furnace Medium Gloves
Skin Dungeon Furnace Medium Helm
Skin Dungeon Furnace Medium Leggings
Skin Dungeon Furnace Medium Shoulders
@rGoRL
Eye Neon Blue
Eye Neon Green
Eye Neon Red
Eye Neon Yellow
Eye Orange
Eye Pure Black
@rHJNS
MapCinematic Achievement Wetland Riverside
@rI4LY
Dye Blacklight
Dye Cobolt
Dye Cyanide
Dye Limonite
Dye Vincent
Dye Violite
@rIXy/
C1 Q1 Asura
@rQlP9
Valley Arch Old
@rXiNx
MONSTER ONLY Armor Fish Pet Family
MONSTER ONLY Bird Pet Family
MONSTER ONLY Canine Pet Family
MONSTER ONLY Devourer Pet Family
MONSTER ONLY Drake Pet Family
MONSTER ONLY Equine Pet Family
MONSTER ONLY Feline Pet Family
MONSTER ONLY Hound of Balthazar Unarmed
MONSTER ONLY Jellyfish Pet Family
MONSTER ONLY Mesmer Illusion Defender
MONSTER ONLY Mesmer Illusion Disenchanter
MONSTER ONLY Mesmer Illusion Empathy
MONSTER ONLY Mesmer Illusion Illusionary Axe MH
MONSTER ONLY Mesmer Illusion Illusionary Axe OH
MONSTER ONLY Mesmer Illusion Illusionary Berserker
MONSTER ONLY Mesmer Illusion Illusionary Lancer
MONSTER ONLY Mesmer Illusion Illusionary Mage
MONSTER ONLY Mesmer Illusion Illusionary Mariner
MONSTER ONLY Mesmer Illusion Illusionary Pistol
MONSTER ONLY Mesmer Illusion Illusionary Rogue
MONSTER ONLY Mesmer Illusion Illusionary Sharpshooter
MONSTER ONLY Mesmer Illusion Illusionary Spear
MONSTER ONLY Mesmer Illusion Illusionary Warlock
MONSTER ONLY Mesmer Illusion Illusionary Whaler
MONSTER ONLY Necromancer Blood Fiend
MONSTER ONLY Necromancer Bone Fiend
MONSTER ONLY Necromancer Bone Minion
MONSTER ONLY Necromancer Jagged Horror
MONSTER ONLY Necromancer Shadow Fiend
MONSTER ONLY Necromancer Shambling Horror
MONSTER ONLY Necromancer Unstable Horror
MONSTER ONLY Pig Pet Family
MONSTER ONLY Plant Iboga Pet Family
MONSTER ONLY Plant Jacaranda Pet Family
MONSTER ONLY Sand Shark Pet Family
MONSTER ONLY Serpent Pet Family
MONSTER ONLY Shark Pet Family
MONSTER ONLY Spider Pet Family
MONSTER ONLY Ursine Pet Family
@riJCH
PvP Season 19
@rlPvq
Dye Exclusive Foretold
Dye Exclusive Guiding Star
Dye Exclusive Prismatic
Dye Exclusive Quartz
Dye Exclusive Scion
Dye Exclusive Vision
@ro0Ct
Mount Jackal Mount NPC
@rtlvD
MapCinematic Achievement Valley Divinity
@rv+tB
Effect Cocoon 	2	1-5
@s+lz9
Alpine Marches
@s/RpY
Skin Ursan Ornamented Axe
Skin Ursan Ornamented Dagger
Skin Ursan Ornamented Focus
Skin Ursan Ornamented Greatsword
Skin Ursan Ornamented Hammer
Skin Ursan Ornamented Mace
Skin Ursan Ornamented Pistol
Skin Ursan Ornamented Rifle
Skin Ursan Ornamented Scepter
Skin Ursan Ornamented Shield
Skin Ursan Ornamented Spear
Skin Ursan Ornamented Staff
Skin Ursan Ornamented Sword
Skin Ursan Ornamented Torch
Skin Ursan Ornamented Warhorn
@s0cNi
Progress Achievement PvP 	1	1-3
Progress Achievement PvP Meta 	2	1-4
Progress Achievement Master Axe
Progress Achievement Master Dagger
Progress Achievement Master Focus
Progress Achievement Master Greatsword
Progress Achievement Master Hammer
Progress Achievement Master Harpoon
Progress Achievement Master Longbow
Progress Achievement Master Mace
Progress Achievement Master Pistol
Progress Achievement Master Rifle
Progress Achievement Master Scepter
Progress Achievement Master Shield
Progress Achievement Master Shortbow
Progress Achievement Master Speargun
Progress Achievement Master Staff
Progress Achievement Master Sword
Progress Achievement Master Torch
Progress Achievement Master Trident
Progress Achievement Master Warhorn
Progress Achievement PvP Capricorn Assaulter
Progress Achievement PvP Capricorn Defender
Progress Achievement PvP Coliseum Assaulter
Progress Achievement PvP Coliseum Defender
Progress Achievement PvP Djinn's Dominion Assaulter
Progress Achievement PvP Djinn's Dominion Defender
Progress Achievement PvP Foefire Assaulter
Progress Achievement PvP Foefire Defender
Progress Achievement PvP Kyhlo Assaulter
Progress Achievement PvP Kyhlo Defender
Progress Achievement PvP Niflhel Assaulter
Progress Achievement PvP Niflhel Defender
Progress Achievement PvP Silent Storm Assaulter
Progress Achievement PvP Silent Storm Defender
Progress Achievement PvP Skyhammer Assaulter
Progress Achievement PvP Skyhammer Defender
Progress Achievement PvP Spirit Watch Assaulter
Progress Achievement PvP Spirit Watch Defender
Progress Achievement Slayer Ambient
Progress Achievement Slayer Awakened
Progress Achievement Slayer Bandit
Progress Achievement Slayer Basilisk
Progress Achievement Slayer Batwing
Progress Achievement Slayer Centaur
Progress Achievement Slayer Devourer
Progress Achievement Slayer Djinn
Progress Achievement Slayer Drake
Progress Achievement Slayer Dredge
Progress Achievement Slayer Elemental
Progress Achievement Slayer Ettin
Progress Achievement Slayer Fish
Progress Achievement Slayer Flame Legion
Progress Achievement Slayer Forged
Progress Achievement Slayer Ghost
Progress Achievement Slayer Giant
Progress Achievement Slayer Grawl
Progress Achievement Slayer Griffon
Progress Achievement Slayer Harpy
Progress Achievement Slayer Hylek
Progress Achievement Slayer Imp
Progress Achievement Slayer Inquest
Progress Achievement Slayer Insect
Progress Achievement Slayer Jotun
Progress Achievement Slayer Krait
Progress Achievement Slayer Minotaur
Progress Achievement Slayer Nightmare Court
Progress Achievement Slayer Ogre
Progress Achievement Slayer Ooze
Progress Achievement Slayer Pirate
Progress Achievement Slayer Plant
Progress Achievement Slayer Raptor
Progress Achievement Slayer Skale
Progress Achievement Slayer Skelk
Progress Achievement Slayer Skritt
Progress Achievement Slayer Spider
Progress Achievement Slayer Troll
Progress Achievement Slayer Undead Dragon
Progress Achievement Slayer Wind Rider
@s1hFY
Mini Pet Guild Siege Golem Blue
Mini Pet Guild Siege Golem Green
Mini Pet Guild Siege Golem Red
@s6aSo
Canine Pet Family
Devourer Pet Family
Drake Pet Family
Equine Pet Family
Feline Pet Family
Moa Pet Family
Sand Shark Pet Family
Serpent Pet Family
Shark Pet Family
Ursine Pet Family
@sGjRa
Bandit Cave
Beetletun Farms
Centaur
Claypool
Dam
Drake
Fishing Village
Garrison
Godslost Swamp
Hunting Lodge
Monastery
Ojon's Lumbermill
Orchard
Trading Post
Wheat
@sIXRf
Marker Dragon Bash Drooburt
Marker Dragon Bash Effigy
Marker Dragon Bash Ship Council
Marker Dragon Bash Travel
Marker Dragon Bash Vendor Candy
Marker Dragon Bash Vendor Food
Marker Dragon Bash Vendor Homestead
Marker Dragon Bash Vendor Weapons
Marker Dragon Bash Vendor Weekly
@sJZum
Research Architecture Level 	1	1-9
Research Art Of War Level 	1	1-9
Research Economy Level 	1	1-9
Research Politics Level 	1	1-9
@sKICI
Branded Charr Intelligence
@sPKJM
Armadillo Ambient
Bee Swarm Ambient
Bug Swarm Ambient
Chicken Ambient
Crab Ambient
Crow Ambient
Deer Ambient
Dog Ambient
Eagle Ambient
Frog Ambient
Mosquito Ambient High
Mosquito Ambient Low
Mosquito Ambient Medium
Osprey Ambient
Rabbit Ambient
Rat Ambient
Raven Ambient
Rooster Ambient
Sparkfly Ambient High
Sparkfly Ambient Low
Sparkfly Ambient Medium
Tropical Bird Ambient
@sQNHE
Cinematic
@sQeRE
GliderSkin MTX Glider Naga Spirit
Item MTX Glider Naga Spirit
@sTr5I
Engineer Shortbow 	1	1-5
Engineer Utility Detonate 	1	1-5
Engineer Utility Throw Mine 	1	1-5
Buff Engineer Utility Elixir R
Buff Engineer Utility Elixir S
Buff Engineer Utility Slick Shoes
Buff Engineer Utility Utility Goggles
Engineer Elite Elixir X
Engineer Elite Mortar
Engineer Elite Mortar Kit
Engineer Elite Mortar Kit Stow
Engineer Elite Supply Crate
Engineer Elite Supply Crate Overcharge
Engineer Utility Bomb Kit
Engineer Utility Bomb Kit Stow
Engineer Utility Elixir B
Engineer Utility Elixir C
Engineer Utility Elixir Gun
Engineer Utility Elixir Gun Stow
Engineer Utility Elixir R
Engineer Utility Elixir S
Engineer Utility Elixir U
Engineer Utility Elixir U Quickening Zephyr
Engineer Utility Flame Turret
Engineer Utility Flame Turret Detonate
Engineer Utility Flamethrower
Engineer Utility Flamethrower Stow
Engineer Utility Grenade Kit
Engineer Utility Grenade Kit Stow
Engineer Utility Harpoon Turret
Engineer Utility Harpoon Turret Detonate
Engineer Utility Net Turret
Engineer Utility Net Turret Detonate
Engineer Utility Personal Battering Ram
Engineer Utility Rifle Turret
Engineer Utility Rifle Turret Detonate
Engineer Utility Rocket Boots
Engineer Utility Rocket Turret
Engineer Utility Rocket Turret Detonate
Engineer Utility Slick Shoes
Engineer Utility Throw Mine
Engineer Utility Throw Mine Detonate
Engineer Utility Thumper Turret
Engineer Utility Thumper Turret Detonate
Engineer Utility Tool Kit
Engineer Utility Tool Kit Stow
Engineer Utility Utility Goggles
@sUixe
Summoned Creature - Dredge Bomber
Summoned Creature - Dredge Rifle
Summoned Creature - Dredge Staff
Summoned Creature - Dredge Sword
@sVVRR
Mini Pet Aetherblade Elementalist
Mini Pet Aetherblade Taskmaster
Mini Pet Aetherblade Thug
Mini Pet Bandit Bomber
Mini Pet Cave Troll
Mini Pet Consortium Pacifier
Mini Pet Ember
Mini Pet Faolain
Mini Pet Flame Legion Effigy
Mini Pet Freshwater Crab
Mini Pet Grawl Berserker
Mini Pet Hazmat Suit
Mini Pet Icebrood Goliath
Mini Pet Iron Legion Soldier
Mini Pet Jotun
Mini Pet King Adelbern
Mini Pet Kodan Icehammer
Mini Pet Largos
Mini Pet Lionguard
Mini Pet Lord Faren
Mini Pet Ministry Guard
Mini Pet Mosquito
Mini Pet Mossheart
Mini Pet Ogre
Mini Pet Poobadoo
Mini Pet Priory Explorer
Mini Pet Priory Historian
Mini Pet Priory Researcher
Mini Pet Salamander Drake
Mini Pet Spider Queen
Mini Pet Swashbuckler
Mini Pet Sylvan Pup
Mini Pet Toxic Courtier
Mini Pet Toxic Knight
Mini Pet Toxic Skale
Mini Pet Tsuru Whitewing
Mini Pet Tybalt
Mini Pet Vigil Marksman
Mini Pet Vigil Tactician
Mini Pet Vigil Warmaster
Mini Pet Vulture Raptor
Mini Pet Whispers Creator
Mini Pet Whispers Keeper
Mini Pet Whispers Lightbringer
@sWQAP
Branded Charr Staff
Branded Charr Sword
Branded Devourer Whiptail
Branded Minotaur
Corrupted Norn Sword
Destroyer Crab Unarmed
Destroyer Harpy Sword
Destroyer Troll Unarmed
Elemental Earth Unarmed
Imp Dark Unarmed
Imp Fire Unarmed
Imp Ice Unarmed
Ooze Blue Unarmed
Ooze Green Unarmed
Ooze Unarmed
Ooze Yellow Unarmed
Undead Abomination Hammer
Undead Chicken Unarmed
Undead Drake Hatchling Unarmed
Undead Drake Unarmed
Undead Giant Unarmed
Undead Grub Unarmed
Undead Harpy Unarmed
Undead Hylek Unarmed
Undead Krait Focus
Undead Krait Javelin
Undead Krait Sword
Undead Shark Unarmed
Undead Spectral Hammer
Undead Spectral Shield
Undead Spectral Sword
Undead Spider Unarmed
Undead Wraith Unarmed
Zombie Dagger
Zombie Hammer
Zombie Scepter
Zombie Shield
Zombie Staff
Zombie Sword
Zombie Torch
Zombie Unarmed
@sWrcM
Buff Explorer Boost
@sZBcE
Skin Exotic Shadow Serpent Axe
Skin Exotic Shadow Serpent Dagger
Skin Exotic Shadow Serpent Focus
Skin Exotic Shadow Serpent Greatsword
Skin Exotic Shadow Serpent Hammer
Skin Exotic Shadow Serpent Mace
Skin Exotic Shadow Serpent Pistol
Skin Exotic Shadow Serpent Rifle
Skin Exotic Shadow Serpent Scepter
Skin Exotic Shadow Serpent Shield
Skin Exotic Shadow Serpent Staff
Skin Exotic Shadow Serpent Sword
Skin Exotic Shadow Serpent Torch
Skin Exotic Shadow Serpent Warhorn
@sbcLW
Cinematic Castaway Human Female
Cinematic Castaway Human Male
Cinematic Castaway Norn Female
Cinematic Castaway Norn Male
Cinematic Castaway Sylvari Female
Cinematic Castaway Sylvari Male
@scyaN
Achievement Halloween Weekly
AchievementCategory Halloween Daily
Progress Achievement Halloween Weekly
@sdUra
Progress Weekly Bastion of the Penitent
Progress Weekly Hall of Chains
Progress Weekly Key of Ahdashim
Progress Weekly Mount Balrior
Progress Weekly Mythwright Gambit
Progress Weekly Salvation Pass
Progress Weekly Spirit Vale
Progress Weekly Stronghold of the Faithful
@sg8M5
AchievementCategory Bonus Event WvW Rush
@shJiN
Buff Birthday Backpack Asura
Buff Birthday Backpack Charr
Buff Birthday Backpack Human
Buff Birthday Backpack Norn
Buff Birthday Backpack Sylvari
Effect Birthday Backpack Asura
Effect Birthday Backpack Charr
Effect Birthday Backpack Human
Effect Birthday Backpack Norn
Effect Birthday Backpack Sylvari
@sk2uB
Test DungeonRewards
@sw0Rl
UNUSED
@sw3k7
Skin Demonflesh Axe
Skin Demonflesh Dagger
Skin Demonflesh Focus
Skin Demonflesh Greatsword
Skin Demonflesh Hammer
Skin Demonflesh Mace
Skin Demonflesh Pistol
Skin Demonflesh Rifle
Skin Demonflesh Scepter
Skin Demonflesh Shield
Skin Demonflesh Staff
Skin Demonflesh Sword
Skin Demonflesh Torch
Skin Demonflesh Warhorn
@syLHP
Progress Adventure Roller Beetle Training Gold
Progress Adventure Roller Beetle Training Silver
@sz25I
Skill DEPRECATED
@t+JS+
Alpine Powder Guild Puzzle Huge
Alpine Powder Guild Puzzle Large
Alpine Powder Guild Puzzle Medium
Alpine Powder Guild Puzzle Small
@t/wVW
Item MTX Glider Shiverpeaks Hunter
@t0yyn
Dye Celestial Blue
Dye Cerulean Night
Dye Cerulean Sky
Dye Dawn
Dye Radiant Brass
Dye Radiant Gold
@t1+20
Item MTX Mini Dwayna's Messenger
Mini Angry Wintersday Gift
Mini Pet Abomination
Mini Pet Bear Cub
Mini Pet Bird Hawk
Mini Pet Bird Raven
Mini Pet Bird Snow Owl
Mini Pet Blue Drake Hatchling
Mini Pet Caithe
Mini Pet Charr Assassin
Mini Pet Corrupted Trahearne
Mini Pet Festive Lord Faren
Mini Pet Fox Kit
Mini Pet Quaggan Ghost
Mini Pet Red Spark
Mini Pet Sabetha
Mini Pet Snow Cougar Cub
Mini Pet Snow Flurry Dragon
@t2xmV
Trophy Dream Ancient
Trophy Dream Ancient Orr
Trophy Dream Ancient Tyria
Trophy Dream Ascalon
Trophy Dream Ascalonians
Trophy Dream Badazar
Trophy Dream Balthazar
Trophy Dream Deep
Trophy Dream Dwayna
Trophy Dream Evon
Trophy Dream Flame Temple
Trophy Dream Future
Trophy Dream Grenth
Trophy Dream Jormag
Trophy Dream Kiel
Trophy Dream Kralkatorrik
Trophy Dream Lyssa
Trophy Dream Melandru
Trophy Dream Mordremoth
Trophy Dream Mossman
Trophy Dream Owain
Trophy Dream Peace
Trophy Dream Scarlet
Trophy Dream Suwash
Trophy Dream Titans
Trophy Dream Ventari
Trophy Dream Zhaitan
Trophy Love Animals
Trophy Love Ascalonian
Trophy Love Dessa
Trophy Love Freedom
Trophy Love Gardening
Trophy Love Harpy
Trophy Love Quaggan
Trophy Love Revolution
Trophy Love Shinies
Trophy Love Solitude
Trophy Love Weeds
@t6UOE
MONSTER ONLY Jubilee Champion Axe
MONSTER ONLY Jubilee Champion Hammer
MONSTER ONLY Jubilee Champion Mace
MONSTER ONLY Jubilee Champion Pistol
MONSTER ONLY Jubilee Champion Shield
MONSTER ONLY Jubilee Champion Sword
@t6dvl
MapCinematic Achievement Alpine Timberland
@t6ozJ
Material Exalted Axe
Material Exalted Dagger
Material Exalted Focus
Material Exalted Greatsword
Material Exalted Hammer
Material Exalted Mace
Material Exalted Pistol
Material Exalted Rifle
Material Exalted Scepter
Material Exalted Shield
Material Exalted Staff
Material Exalted Sword
Material Exalted Torch
Material Exalted Warhorn
@tATrR
Charr Car
Test Dummy Champion
Undead Chicken Champion
@tBVKB
Progress Adventure Beetle Feast Daily
Progress Adventure Beetle Feast Gold
Progress Adventure Beetle Feast Silver
Progress Adventure Bugs in Branches Daily
Progress Adventure Bugs in Branches Gold
Progress Adventure Bugs in Branches Silver
Progress Adventure Drone Race Daily
Progress Adventure Drone Race Gold
Progress Adventure Drone Race Silver
Progress Adventure Flying Circus Daily
Progress Adventure Flying Circus Gold
Progress Adventure Flying Circus Silver
Progress Adventure Sanctum Scramble Daily
Progress Adventure Sanctum Scramble Gold
Progress Adventure Sanctum Scramble Silver
Progress Adventure Shooting Gallery Daily
Progress Adventure Shooting Gallery Gold
Progress Adventure Shooting Gallery Silver
@tDII+
Cave Ice 01
@tDzd7
Achievement Birthday 	2	1-20
@tFRe6
Cave 01
@tFpsG
DEPRECATED 	3	1-3
@tGUug
Revenant Facet of Nature
Revenant Legendary Dragon Stance
@tHytW
Skin Abomination Axe
Skin Abomination Dagger
Skin Abomination Focus
Skin Abomination Greatsword
Skin Abomination Hammer
Skin Abomination Mace
Skin Abomination Pistol
Skin Abomination Rifle
Skin Abomination Scepter
Skin Abomination Shield
Skin Abomination Staff
Skin Abomination Sword
Skin Abomination Torch
Skin Abomination Warhorn
@tI7gC
Buff Willbender Heal
Willbender Elite
Willbender Heal
@tIHbZ
Buff Mounts Disabled
@tKjQQ
DELETE 	2	1-4
@tO/eF
Mail Carrier Anniversary
Mail Carrier Aviator Quaggan
Mail Carrier Confetti
Mail Carrier Gifts
Mail Carrier Griffon
Mail Carrier Parrot
Mail Carrier Raven
Mail Carrier Red Envelope
Mail Carrier Revenant
Mail Carrier Snow Owl
@tS+Hc
MapCinematic Achievement Valley Wilderness
@tU673
Achievement Adventure Beetle Feast Gold
Achievement Adventure Beetle Feast Silver
Achievement Adventure Bugs in Branches Gold
Achievement Adventure Bugs in Branches Silver
Achievement Adventure Drone Race Gold
Achievement Adventure Drone Race Silver
Achievement Adventure Flying Circus Gold
Achievement Adventure Flying Circus Silver
Achievement Adventure Sanctum Scramble Gold
Achievement Adventure Sanctum Scramble Silver
Achievement Adventure Shooting Gallery Gold
Achievement Adventure Shooting Gallery Silver
@tVV9v
DELETE ME
@tY7x5
Waterfall Medium 	1	15-18,21,24
Waterfall Thin 	2	1-3
Waterfall Thin Mist 	2	1-5
Waterfall Wall 	2	1-9
@tbzdd
Mini Pet Tequatl
@tdt7x
Daily Login 	2	0-27
@tfeUN
Jade City
Jade Deep
Jade Forest
Jade Hub
Jade Isles
Jade Sea
@thrv5
Effect Glider Jeweled Scarab
Effect Glider Jeweled Scarab Asura
Effect Glider Jeweled Scarab Charr
Effect Glider Jeweled Scarab Norn
@tlbjN
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@tmAzE
Clothing Pirate Boots
Clothing Pirate Coat
Clothing Pirate Gloves
Clothing Pirate Leggings
Grenth Hood Heavy Helm
Grenth Hood Light Helm
Grenth Hood Medium Helm
Lava Heavy Boots
Lava Heavy Coat
Lava Heavy Gloves
Lava Heavy Helm
Lava Heavy Leggings
Lava Heavy Shoulders
Lava Light Boots
Lava Light Coat
Lava Light Gloves
Lava Light Helm
Lava Light Leggings
Lava Light Shoulders
Lava Medium Boots
Lava Medium Coat
Lava Medium Gloves
Lava Medium Helm
Lava Medium Leggings
Lava Medium Shoulders
Phalanx Heavy Boots
Phalanx Heavy Coat
Phalanx Heavy Gloves
Phalanx Heavy Helm
Phalanx Heavy Leggings
Phalanx Heavy Shoulders
Trickster Light Boots
Trickster Light Coat
Trickster Light Gloves
Trickster Light Helm
Trickster Light Leggings
Trickster Light Shoulders
Viper Medium Boots
Viper Medium Coat
Viper Medium Gloves
Viper Medium Helm
Viper Medium Leggings
Viper Medium Shoulders
Zodiac Heavy Boots
Zodiac Heavy Coat
Zodiac Heavy Gloves
Zodiac Heavy Helm
Zodiac Heavy Leggings
Zodiac Heavy Shoulders
Zodiac Light Boots
Zodiac Light Coat
Zodiac Light Gloves
Zodiac Light Helm
Zodiac Light Leggings
Zodiac Light Shoulders
Zodiac Medium Boots
Zodiac Medium Coat
Zodiac Medium Gloves
Zodiac Medium Helm
Zodiac Medium Leggings
Zodiac Medium Shoulders
@tmGkI
Barrier
Blade
Buff
Dismounts
Explosion
Interval
Percent
Pierces
Pull
Radius
Range
Trigger
Unblockable
Width
@trF5N
Jungle Mordrem Troll Insect Swarm
Jungle Mordrem Troll Veteran
@tsYKV
NavigationLinkDef 	2	2-505
NavigationNodeDef 	2	2-305
NavigationLinkDef
NavigationNodeDef
@u+fIc
Mini Pet Steam Hulk
Mini Pet Steam Minotaur
@u/HTi
Buff Gliding Stealth
@u5Vjt
Nightmare Court Eviscerate
@u6E84
Audio Water 	1	1-4
@uCGlw
Action Cam
@uDxkz
Chatter Rata Novus Golem
@uFFbK
Marker Closing Ceremony
Marker Opening Ceremony
@uFoaA
NavigationLinkDef 	2	2-50,54
NavigationNodeDef 	2	2-33
NavigationLinkDef
NavigationNodeDef
@uGJzF
Tournament Refund
@uLv1l
MONSTER ONLY Scarab Air Unarmed
Scarab Intelligence
Transform Scarab Air
@uN0ft
Tool Salvage Kit
Tool Salvage Kit PvP
@uObJt
PvP Season 34
@uP1TW
Progress Super Adventure Box
@uPgiK
AudioDef 	2	2-9
AudioDef
@udJsE
Cave 02
Cave 03
Cave Ice 01
@umVbK
Skin Dragon Bash Sacred Crystal Axe
Skin Dragon Bash Sacred Crystal Dagger
Skin Dragon Bash Sacred Crystal Focus
Skin Dragon Bash Sacred Crystal Greatsword
Skin Dragon Bash Sacred Crystal Hammer
Skin Dragon Bash Sacred Crystal Longbow
Skin Dragon Bash Sacred Crystal Mace
Skin Dragon Bash Sacred Crystal Pistol
Skin Dragon Bash Sacred Crystal Rifle
Skin Dragon Bash Sacred Crystal Scepter
Skin Dragon Bash Sacred Crystal Shield
Skin Dragon Bash Sacred Crystal Spear
Skin Dragon Bash Sacred Crystal Staff
Skin Dragon Bash Sacred Crystal Sword
Skin Dragon Bash Sacred Crystal Torch
Skin Dragon Bash Sacred Crystal Warhorn
@uqpvt
Dye Bloodstone Coral
Dye Bloodstone Dark Coral
Dye Bloodstone Dark Indigo
Dye Bloodstone Dark Violet
Dye Bloodstone Indigo
Dye Bloodstone Violet
@uwiJr
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@uyhha
Progress Achievement Desert Torment Champion Bounties
Progress Achievement Desert Torment Legendary Bounties
@v+XAY
Fireworks
Fireworks Lunar
Fireworks Lunar Great
@v1+L7
Cave 01
Cave 02
@v22+q
Revenant Conduit
Revenant Corruption
Revenant Devastation
Revenant Herald
Revenant Invocation
Revenant Renegade
Revenant Retribution
Revenant Salvation
@v2gXL
Structure Cloth 	2	1-10
Structure Metal 	2	1-5
Structure Stone 	2	1-18
@v7Cyc
Entrance Fountain 	2	1-3
@v8tHi
Dye Aureus
Dye Crimson Lion
Dye Golden Lion
Dye Imperial Gold
Dye Imperial Red
@vBIKa
Cave Machine
@vCNJ2
Cave 01
@vGpvC
Cave 	2	1,11-19
@vIFdA
MapCinematic Achievement Wetland Grove
@vNoXx
Alpine Keep
@vOQYx
MapCinematic Guild Content Event Alpine Crest
MapCinematic Guild Content Event Alpine Glacier
MapCinematic Guild Content Event Alpine Slope
MapCinematic Guild Content Event Regrown Hawke
MapCinematic Guild Content Event Regrown Range
MapCinematic Guild Content Event Valley Headland
MapCinematic Guild Content Event Valley Lost
@vVx6/
Skin Dungeon Dragon Heavy Boots
Skin Dungeon Dragon Heavy Coat
Skin Dungeon Dragon Heavy Gloves
Skin Dungeon Dragon Heavy Helm
Skin Dungeon Dragon Heavy Leggings
Skin Dungeon Dragon Heavy Shoulders
Skin Dungeon Dragon Light Boots
Skin Dungeon Dragon Light Coat
Skin Dungeon Dragon Light Gloves
Skin Dungeon Dragon Light Helm
Skin Dungeon Dragon Light Leggings
Skin Dungeon Dragon Light Shoulders
Skin Dungeon Dragon Medium Boots
Skin Dungeon Dragon Medium Coat
Skin Dungeon Dragon Medium Gloves
Skin Dungeon Dragon Medium Helm
Skin Dungeon Dragon Medium Leggings
Skin Dungeon Dragon Medium Shoulders
@va+Ve
Jungle Point 	3	81-99
@vbNLH
Recipe Trident Precursor T	1	1-3
Trophy Krait Focusing Crystal
@vdfSs
Mini Pet WvW Catmander Blue
Mini Pet WvW Catmander Yellow
Mini Pet WvW Dolyak
@veZHv
PvP Season 05
@venpf
NPC Braham Mace
NPC Braham Shield
@vgBMx
Container Zephyrite Lightning Helm
Container Zephyrite Sun Helm
Container Zephyrite Wind Helm
@vi2l3
AchievementCategory Lunar New Year Old
@vl8Av
DEPRECATED TEST 	3	1-3
@vltqK
Container Birthday Armor Heavy
Container Birthday Armor Light
Container Birthday Armor Medium
Container Birthday Backpack and Weapon Pack
Skin Birthday Backpack Asura
Skin Birthday Backpack Charr
Skin Birthday Backpack Human
Skin Birthday Backpack Norn
Skin Birthday Backpack Sylvari
Skin Birthday Weapon Axe
Skin Birthday Weapon Dagger
Skin Birthday Weapon Focus
Skin Birthday Weapon Greatsword
Skin Birthday Weapon Hammer
Skin Birthday Weapon Longbow
Skin Birthday Weapon Mace
Skin Birthday Weapon Pistol
Skin Birthday Weapon Rifle
Skin Birthday Weapon Scepter
Skin Birthday Weapon Shield
Skin Birthday Weapon Shortbow
Skin Birthday Weapon Spear
Skin Birthday Weapon Staff
Skin Birthday Weapon Sword
Skin Birthday Weapon Torch
Skin Birthday Weapon Warhorn
@vmQzL
Marker Camp Director
@vn2YD
MONSTER ONLY Mark II Inquest Bomb
MONSTER ONLY Mark II Inquest Dagger
MONSTER ONLY Mark II Inquest Focus
MONSTER ONLY Mark II Inquest Gun
MONSTER ONLY Mark II Inquest Hammer
MONSTER ONLY Mark II Inquest Mace
MONSTER ONLY Mark II Inquest Pistol
MONSTER ONLY Mark II Inquest Wrench
@voLpO
Title Abaddon's Mouth
Title Anvil Rock
Title Arborstone
Title Augury Rock
Title Aurora Glade
Title Baruch Bay
Title Blackgate
Title Blacktide
Title Borlis Pass
Title Crystal Desert
Title Darkhaven
Title Desolation
Title Devona's Rest
Title Dragonbrand
Title Drakkar Lake
Title Dzagonur
Title Ehmry Bay
Title Elona Reach
Title Eredon Terrace
Title Far Shiverpeaks
Title Ferguson's Crossing
Title Fort Aspenwood
Title Fort Ranik
Title Gandara
Title Gate of Madness
Title Gunnar's Hold
Title Henge of Denravi
Title Isle of Janthir
Title Jade Quarry
Title Jade Sea
Title Kaineng
Title Kodash
Title Maguuma
Title Miller's Sound
Title Northern Shiverpeaks
Title Piken Square
Title Ring of Fire
Title Riverside
Title Ruins of Surmia
Title Sea of Sorrows
Title Seafarer's Rest
Title Sorrow's Furnace
Title Stormbluff Isle
Title Tarnished Coast
Title Underworld
Title Vabbi
Title Vizunah Square
Title Whiteside Ridge
Title Yak's Bend
@vpMSE
Item Mini Jade Forest Jade Brotherhood Junker
Item Mini Jade Forest Speaker Ritualist
Item Mini Jade Forest Wallow
Item Mini Jade Isles Kappa
Item Mini Jade Isles Naga Wavecaller
@vrMII
Mount Warclaw Mount NPC
@vtwnk
QA Henchmen Elementalist Staff
QA Henchmen Elementalist Trident
QA Henchmen Engineer Rifle
QA Henchmen Guardian Spear
QA Henchmen Guardian Staff
QA Henchmen Ranger Greatsword
QA Henchmen Ranger Harpoon Gun
QA Henchmen Revenant Spear
QA Henchmen Summon
QA Henchmen Thief Spear
QA Henchmen Warrior Hammer
QA Henchmen Warrior Spear
Test Steady Harpoon
Test Steady Speargun
Test Steady Trident
@vvLA+
Achievement Lunar New Year Weekly
AchievementCategory Dragon Ball
AchievementCategory Lunar New Year
AchievementCategory Lunar New Year Daily
Progress Achievement Lunar New Year Weekly
@vxiOX
MapCinematic Achievement Regrown Ashford
@w/tg6
Team Guild PvP Blue
Team Guild PvP Green
Team Guild PvP Red
@w0bMu
Jellyfish Transform Buff
Jellyfish Transform Charge
Jellyfish Transform Poison Cloud
Jellyfish Transform Tail Whip
@w0ySD
MapCinematic Achievement Alpine Powder
@w5D+2
Bar Brawl Abaddon's Absinthe
Bar Brawl Broken Bottle
Bar Brawl Dwayna's Draft
Bar Brawl Empty Bottle
Bar Brawl Grenth's Grog
Bar Brawl Unarmed
Bundle Sport Unarmed
Skritt Broken Bottle
Skritt Empty Bottle
@w8Ins
Dungeon Estate Bandit Bomb
Dungeon Estate Bandit Rifle
Dungeon Estate Bandit Shield
Dungeon Estate Bandit Sword
Dungeon Estate Ministry Greatsword
Dungeon Estate Ministry Mace
Dungeon Estate Ministry Shield
Dungeon Estate Ministry Staff
Dungeon Estate Ministry Sword
Dungeon Estate Separatist Dagger
Dungeon Estate Separatist Rifle
Dungeon Estate Separatist Staff
Dungeon Estate Separatist Sword
@wH1Lk
NavigationLinkDef 	2	2-15,17-20,72-73,452-459,464-479
NavigationNodeDef 	2	2-19,34-35,66-67,96,116-123,159-170
NavigationLinkDef
NavigationNodeDef
@wIuAb
Armory
Ascalon City
Devast
Exterminatus
Ghostsummit
Irondock
Lake Adorea
Lake Feritas
Ogre Camp
Separatists
Sharptail Encampment
Skale
Tela Range
Temperus
Wrecking Yard
@wMH9f
Reward Track Jade City
Reward Track Jade Deep
Reward Track Jade Forest
Reward Track Jade Isles
Reward Track Jade Sea
@wPDL+
Mad King Shield
Mad King Sword
@wRbrE
NavigationLinkDef 	2	2-22,24-32,34-279
NavigationNodeDef 	2	2-19,21-29,31-219
NavigationLinkDef
NavigationNodeDef
@wWHls
Ranger Pet Otter
Ranger Pet Raptor Swiftwing
Ranger Pet Vampire Bat
@wY3cJ
Blue Fireworks
Buff Consumable Fractal Defensive
Buff Consumable Fractal Mobility
Buff Consumable Fractal Offensive
Buff Consumable Invisibility
Green Fireworks
Red Fireworks
@wYPa1
MONSTER ONLY Quaggan Pirate Spear
@wYR5p
Campfire 	2	1-4
@wZY+N
Alpine Crest
Alpine Glacier
Alpine Hall
Alpine Monument
Alpine Powder
Alpine Slope
Alpine Slope Marionette Squad
Alpine Snowline
Alpine Timberland
Arid DryTop
Arid Sandcastle
Arid Sandcastle Tutorial
Citadel Ash Tribune
Citadel Blood Tribune
Citadel Command
Citadel Home
Competitive PvP Asura Arena
Competitive PvP Battle of Champion's Dusk
Competitive PvP Battle of Kyhlo
Competitive PvP Brand
Competitive PvP Coast
Competitive PvP Coast 2
Competitive PvP Coast 3
Competitive PvP Courtyard
Competitive PvP Courtyard Arena
Competitive PvP Eternal Coliseum
Competitive PvP Forest of Niflhel
Competitive PvP Golem
Competitive PvP Icelake
Competitive PvP Infection 2
Competitive PvP Islands
Competitive PvP Lobby
Competitive PvP Mocap
Competitive PvP Skyhammer
Competitive PvP Spirit Watch
Competitive PvP Tower Assault
Competitive PvP Tutorial
Competitive PvP Vine
Competitive PvP Volcano
Competitive PvP Wall
Complex Activity Assassin
Complex Council
Complex Home
Divinity Throne
Grove Home
Grove Tree
Hall Activity Keg Brawl
Hall Home
PR Alpine Crest
PR Alpine Hall
PR Alpine Powder
PR Alpine Snowline
PR Regrown Ashford
PR Regrown Citadel
PR Regrown Flame
PR Regrown Gullet
PR Valley Estate
PR Valley Hill
PR Valley Reach
PR Valley Settlement
PR Valley Wilderness
PR Wetland Complex
PR Wetland Glade
PR Wetland Grotto
PR Wetland Grove
PR Wetland Riverside
Regrown Ashford
Regrown Brand
Regrown Citadel
Regrown Flame
Regrown Gullet
Regrown Hawke
Regrown Range
Risen Beachhead
Risen Caladbolg 03
Risen Cliff
Risen Shore
Risen Trinity
Valley Arch
Valley Arch Kiel Office
Valley Arch Raid Lobby
Valley Arch Raid Training
Valley Claw
Valley Coast
Valley Divinity
Valley Headland
Valley Hill
Valley Reach
Valley Settlement
Valley Wilderness
Wetland Bayou
Wetland Cape
Wetland Complex
Wetland Glade
Wetland Grotto
Wetland Grove
Wetland Riverside
WvW KvK
@we8Ya
Thief Acrobatics
Thief Collector
Thief Critical Strikes
Thief Deadeye
Thief Deadly Arts
Thief Shadow Arts
Thief Trickery
@wg9Rw
Cave Ice 01
Cave Ice 02
@wm9GY
Achievement Explorer Jade Forest
Achievement Explorer Jade Isles
Achievement Explorer Jade Sea
Progress Achievement Explorer Jade City
Progress Achievement Explorer Jade Forest
Progress Achievement Explorer Jade Isles
Progress Achievement Explorer Jade Sea
@wq5w7
NavigationLinkDef 	2	2-24,26-38
NavigationNodeDef 	2	2-25
NavigationLinkDef
NavigationNodeDef
@wqpzZ
Shadhavar Intelligence
@wr5Um
Consumable Sentinel Rifle
@wrISa
NavigationLinkDef 	2	2-480
NavigationNodeDef 	2	2-303
NavigationLinkDef
NavigationNodeDef A
NavigationNodeDef B
NavigationNodeDef C
NavigationNodeDef D
NavigationNodeDef E
NavigationNodeDef F
NavigationNodeDef G
NavigationNodeDef H
NavigationNodeDef I
NavigationNodeDef J
NavigationNodeDef K
NavigationNodeDef L
NavigationNodeDef M
@wuv6l
Bundle Coin Smoke Bomb
@wvoVO
PvP Season 43
@wyEeW
Buff Krait Oil
@x+uxE
Ranger Archer
Ranger Beastmastery
Ranger Druid
Ranger Marksmanship
Ranger Nature Magic
Ranger Skirmishing
Ranger Soulbeast
Ranger Wilderness Survival
@x06H+
Mini Pet Abomination
Mini Pet Avatar of the Tree
Mini Pet Axemaster Hareth
Mini Pet Bear Cub
Mini Pet Blue Drake Hatchling
Mini Pet Charr Car
Mini Pet Drooburt's Ghost
Mini Pet Festive Lord Faren
Mini Pet Forgal
Mini Pet Fox Kit
Mini Pet Moose
Mini Pet Pact Airship
Mini Pet Pocket Raptor
Mini Pet Sabetha
Mini Pet Sand Giant
Mini Pet Sieran
Mini Pet Snow Cougar Cub
Mini Pet Snow Flurry Dragon
Mini Pet Stonehead
Mini Pet Trahearne
Mini Pet Vinetooth Faolain
@x0f9P
Mini Pet Holographic Zinn
@x0oGl
Buff Ranger Utility Flame Trap
Buff Ranger Utility Frost Trap
Buff Ranger Utility Guard
Buff Ranger Utility Lightning Reflexes
Buff Ranger Utility Quickening Zephyr
Buff Ranger Utility Viper's Nest Trap
Entangle Binding Roots Elite
Ranger Elite Entangle
Ranger Elite Entangle Binding Roots
Ranger Utility Flame Trap
Ranger Utility Frost Spirit
Ranger Utility Frost Trap
Ranger Utility Guard
Ranger Utility Lightning Reflexes
Ranger Utility Muddy Terrain
Ranger Utility Protect Me
Ranger Utility Quickening Zephyr
Ranger Utility Sharpening Stone
Ranger Utility Sic 'Em
Ranger Utility Signet of Renewal
Ranger Utility Signet of Stone
Ranger Utility Signet of the Hunt
Ranger Utility Signet of the Wild
Ranger Utility Spike Trap
Ranger Utility Stone Spirit
Ranger Utility Storm Spirit
Ranger Utility Sun Spirit
Ranger Utility Viper's Nest
Spirit Frost
Spirit Frost Water
Spirit Nature Renewal
Spirit Nature Renewal Water
Spirit Stone
Spirit Stone Water
Spirit Storm
Spirit Storm Water
Spirit Sun
Spirit Sun Water
Water Spirit
Water Spirit Water
@x1sfo
InstanceEntry Caladbolg 	2	1-3
@x2SIF
Effect Glider Fluffy Clouds
GliderSkin MTX Glider Fluffy Clouds
Item MTX Glider Fluffy Clouds
@x4wfH
Dye Charred
Dye Cinders
Dye Deep Glacial Sky
Dye Deep Glacial Teal
Dye Flame
Dye Flare
Dye Glacial Sky
Dye Glacial Teal
Dye Molten
Dye Pyre
Dye Shiver Sea
Dye Shiver Sky
@x9sfB
Mail Refugee Asura
Mail Refugee Charr
Mail Refugee Human
Mail Refugee Norn
Mail Refugee Sylvari
@xBB6X
Cave Ice 01
@xD7fp
Location Camera 	2	1-12
@xFtqX
Water Djinn Water Form
@xI8m9
Desert Bluffs
@xJk16
Skin MTX Fishing Rod Mad King
Skin MTX Fishing Rod Midnight Lotus
Skin MTX Fishing Rod Red Crane
@xLhUW
PvP Season 10
@xSPpT
PvP Season 23
@xWn4D
AchievementCategory Item Collections Basic
AchievementCategory Item Collections Festival
AchievementCategory Item Collections Legendary Armor
AchievementCategory Item Collections Legendary Backpack
AchievementCategory Item Collections Legendary Trinkets
AchievementCategory Item Collections Legendary Weapons
AchievementCategory Item Collections Rare
AchievementCategory Item Collections Specializations
@xXt6/
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@xXyAY
PvP Trebuchet Turn Left
PvP Trebuchet Turn Right
@xYDfZ
Buff Mesmer Utility Decoy
Buff Mesmer Utility Illusion of Life
Buff Mesmer Utility Signet of Domination
Buff Mesmer Utility Signet of Illusions
Buff Mesmer Utility Signet of Inspiration
Buff Mesmer Utility Signet of Midnight
Mesmer Elite Morph
Mesmer Utility Arcane Thievery
Mesmer Utility Blink
Mesmer Utility Decoy
Mesmer Utility Feedback
Mesmer Utility Illusion of Life
Mesmer Utility Mantra of Concentration
Mesmer Utility Mantra of Concentration 02
Mesmer Utility Mantra of Distraction
Mesmer Utility Mantra of Pain
Mesmer Utility Mantra of Resolve
Mesmer Utility Mirror Images
Mesmer Utility Null Field
Mesmer Utility Signet of Domination
Mesmer Utility Signet of Illusions
Mesmer Utility Signet of Inspiration
Mesmer Utility Signet of Midnight
Mesmer Utility Veil
@xZEoF
PvP Season 40
@xegz2
Dye Exclusive Alemoot
Dye Exclusive Exodus
Dye Exclusive Havroun
Dye Exclusive Hunt
Dye Exclusive Legend
Dye Exclusive Spirits
@xeiXZ
Mystic Forge PvP Axe Token
Mystic Forge PvP Consumable Token
Mystic Forge PvP Crystal
Mystic Forge PvP Dagger Token
Mystic Forge PvP Focus Token
Mystic Forge PvP Free Tournament Token
Mystic Forge PvP Greatsword Token
Mystic Forge PvP Hammer Token
Mystic Forge PvP Heavy Boots Token
Mystic Forge PvP Heavy Coat Token
Mystic Forge PvP Heavy Gloves Token
Mystic Forge PvP Heavy Helm Token
Mystic Forge PvP Heavy Leggings Token
Mystic Forge PvP Light Boots Token
Mystic Forge PvP Light Coat Token
Mystic Forge PvP Light Gloves Token
Mystic Forge PvP Light Helm Token
Mystic Forge PvP Light Leggings Token
Mystic Forge PvP Longbow Token
Mystic Forge PvP Mace Token
Mystic Forge PvP Medium Boots Token
Mystic Forge PvP Medium Coat Token
Mystic Forge PvP Medium Gloves Token
Mystic Forge PvP Medium Helm Token
Mystic Forge PvP Medium Leggings Token
Mystic Forge PvP Orb
Mystic Forge PvP Paid Tournament Token
Mystic Forge PvP Pistol Token
Mystic Forge PvP Rifle Token
Mystic Forge PvP Scepter Token
Mystic Forge PvP Shield Token
Mystic Forge PvP Staff Token
Mystic Forge PvP Sword Token
Mystic Forge PvP Torch Token
Mystic Forge PvP Trident Token
Mystic Forge PvP Warhorn Token
@xetH4
Cave 03
@xiH0R
UNUSED
@xiT1f
Hair Aquamarine
Hair Banana Milk
Hair Hazel Green
Hair Light Cyan
Hair Magenta
Hair Moonlight Blue
@xoM7H
NavigationLinkDef 	2	2-58,147-217
NavigationNodeDef 	2	2-46,72-73,75,91-135
NavigationLinkDef
NavigationNodeDef
@xvoWx
Skin Dungeon Shaman Heavy Boots
Skin Dungeon Shaman Heavy Coat
Skin Dungeon Shaman Heavy Gloves
Skin Dungeon Shaman Heavy Helm
Skin Dungeon Shaman Heavy Leggings
Skin Dungeon Shaman Heavy Shoulders
Skin Dungeon Shaman Light Boots
Skin Dungeon Shaman Light Coat
Skin Dungeon Shaman Light Gloves
Skin Dungeon Shaman Light Helm
Skin Dungeon Shaman Light Leggings
Skin Dungeon Shaman Light Shoulders
Skin Dungeon Shaman Medium Boots
Skin Dungeon Shaman Medium Coat
Skin Dungeon Shaman Medium Gloves
Skin Dungeon Shaman Medium Helm
Skin Dungeon Shaman Medium Leggings
Skin Dungeon Shaman Medium Shoulders
@xy1C7
Bard Utility 	2	1-4
Bard Heal
@y+KNL
Regrown Hatchery
@y0PVl
Mini Axemaster Hareth
Mini Bear Cub
Mini Blue Drake Hatchling
Mini Caithe
Mini Celestial Rooster
Mini Charr Assassin
Mini Charr Car
Mini Clockheart
Mini Corrupted Trahearne
Mini Dolyak Calf
Mini Fawn
Mini Festive Lord Faren
Mini Forgal
Mini Fox Kit
Mini Ghost Carlotta
Mini Jungle Wurm Head
Mini Mai Trin
Mini Molten Firestorm
Mini Pet WvW Catmander Blue
Mini Pet WvW Catmander Yellow
Mini Pet WvW Dolyak
Mini Pocket Raptor
Mini Puppy
Mini Quaggan Ghost
Mini Quaggan Pirate
Mini Red Spark
Mini Reef Drake
Mini Reef Karka
Mini Reef Karka Hatchlings
Mini Reef Rider
Mini Sabetha
Mini Sieran
Mini Snow Cougar Cub
Mini Southsun Faren
Mini Southsun Kasmeer
Mini Spooky Ghost
Mini Spooky Ghost Skeleton
Mini Spooky Skeleton
Mini Spooky Spider
Mini Stonehead
Mini Tequatl
Mini Trahearne
Mini Vinetooth Faolain
Mini Wintersday Doll
Mini Wintersday Golem
Mini Wintersday Snowman
Mini Wintersday Ventari
@y3/48
Cave 02
Cave 03
Cave Ice 01
@y46fR
Mount Pig Mount NPC
@y6xUU
Scarlet Hologram Blue
Scarlet Hologram Green
Scarlet Hologram Prime
Scarlet Hologram Red
Scarlet Hologram Ultraviolet
@y7FnF
Revenant Downed 	1	1-3
Revenant Spear 	1	1-5
Revenant Staff 	1	2-4
Revenant Trident 	1	1-5
Buff Revenant Spear 3
Buff Revenant Spear 4
Buff Revenant Staff 2
Buff Revenant Trident 5
Revenant Anguish Swipe
Revenant Brutal Blade
Revenant Echoing Eruption
Revenant Frigid Blitz
Revenant Legendary Assassin Stance
Revenant Legendary Centaur Stance
Revenant Legendary Demon Stance
Revenant Legendary Dwarf Stance
Revenant Manifest Toxin
Revenant Misery Swipe
Revenant Preparation Thrust
Revenant Rift Slash
Revenant Searing Fissure
Revenant Surge of the Mists
@y8sci
Skin MTX Fishing Rod Salmon Run
@y9nBR
Crown Pavilion Waypoint
@yEtSN
Clothing Default Boots
Clothing Default Coat
Clothing Default Leggings
@yLy/V
DEPRECATED
DEPRECATED 02
DEPRECATED 03
@yR4Ga
Cave 01
@ySME1
UNUSED
@ySOFl
Cave 	2	1-11
@ySwVl
Mini Pet Queen Jennah
@yXVv4
Dye Glint's Ambition
Dye Glint's Crystal
Dye Glint's Isolation
Dye Glint's Purview
Dye Glint's Rebellion
Dye Glint's Sanctuary
@yXsqc
AudioDef
AudioDef 02
@yZxzl
Forged Shieldbearer Bash
@ybhG9
Desert Reward Recipe Item
@yepKT
Proficiency Mesmer Axe
Proficiency Mesmer Chronomancer
Proficiency Mesmer Dagger
Proficiency Mesmer Rifle
@yh6Fo
Hair Cotton Candy
Hair Cotton Candy Dark
Hair Cotton Candy Light
Hair Lime
Hair Lime Dark
Hair Lime Light
Hair Peach
Hair Peach Dark
Hair Peach Light
@yjODX
Bug Swarm Unarmed
Bull Unarmed
Corrupted Wolf Unarmed
Crab Unarmed
Devourer Unarmed Siege
Drake Ice
Drake Ice Hatchling
Drake Marsh
Drake Marsh Champion
Drake Marsh Hatchling
Drake River
Drake River Champion
Drake River Hatchling
Drake Salamander
Drake Salamander Champion
Drake Salamander Hatchling
Griffon Unarmed Air
Griffon Unarmed Land
Grub Forest Unarmed
Grub Unarmed
Minotaur Bull Unarmed
Minotaur Unarmed
Moa Unarmed Red
Moa Unarmed White
Moa Unarmed Yellow
Raven Unarmed
Shark Unarmed
Troll Jungle Unarmed
Troll Snow Unarmed
Troll Unarmed
Wurm Unarmed
@ylJ+m
Living World Merchant
@yuB0G
Dragon Bash Utility Elixir S
@yuv+U
Mini Roller Beetle
@yw3sC
Legendary Axe Gift
Legendary Dagger Gift
Legendary Focus Gift
Legendary Gift of Battle
Legendary Gift of Color
Legendary Gift of Darkness
Legendary Gift of Energy
Legendary Gift of Entertainment
Legendary Gift of Exploration
Legendary Gift of Fortune
Legendary Gift of Heroes
Legendary Gift of History
Legendary Gift of Ice
Legendary Gift of Light
Legendary Gift of Lightning
Legendary Gift of Magic
Legendary Gift of Maguuma
Legendary Gift of Maguuma Mastery
Legendary Gift of Mastery
Legendary Gift of Metal
Legendary Gift of Might
Legendary Gift of Music
Legendary Gift of Nature
Legendary Gift of Runes
Legendary Gift of Sigils
Legendary Gift of Stealth
Legendary Gift of Water
Legendary Gift of Weather
Legendary Gift of Wood
Legendary Hammer Gift
Legendary Liquid Flame
Legendary Liquid Quicksilver
Legendary Longbow Gift
Legendary Mace Gift
Legendary Mystic Tribute
Legendary Pistol Gift
Legendary Rifle Gift
Legendary Runestone
Legendary Scepter Gift
Legendary Shield Gift
Legendary Shortbow Gift
Legendary Spear Gift
Legendary Staff Gift
Legendary Statue Eel
Legendary Statue Shark
Legendary Statue Unicorn
Legendary Statue Wolf
Legendary Sword Gift
Legendary Torch Gift
Legendary Trident Gift
Legendary Warhorn Gift
Mystic Clover
Recipe Gift Blood
Recipe Gift Bones
Recipe Gift Claws
Recipe Gift Dust
Recipe Gift Fangs
Recipe Gift Scales
Recipe Gift Venom
@yw6PB
Cave Ice 01
Cave Machine 01
@z+xFB
Buff Common Knockback
@z2dNJ
Infinite Hub
@z4D/g
Dye Exclusive Baby Blue
Dye Exclusive Blue Steel
Dye Exclusive Ghost
Dye Exclusive Lapis
Dye Exclusive Powder Blue
Dye Exclusive Resolution
Dye Exclusive Valor
Dye Exclusive Zaffre
@z5nKx
Snowball Transform Black
Snowball Transform Blue
Snowball Transform Brown
Snowball Transform Green
Snowball Transform Orange
Snowball Transform Purple
Snowball Transform Red
Snowball Transform Yellow
@z5r66
NavigationLinkDef 	2	2-355,359,367,369,372-397,399-424,427-432,434-446,448-449,451-543,545-571,573,578-582,584-597
NavigationNodeDef 	2	2-223,227-247,249-253,255-268,270-272,274-293,296-301,305-317,319-330,332-369,371-383,387,391-395,397-405,407
NavigationLinkDef
NavigationNodeDef
@z799P
Cave 01
@z8j1M
Achievement Crow Catcher
Progress Crow Catcher
@zB9PI
C1 Q1 Charr
@zBDc9
Activity Assassin
Activity Bar Brawl
Activity Keg Brawl
Activity Southsun Survival
@zDf/v
Test Intelligence
@zHHVd
Cave 01
@zIfwk
Krait Tint Blue
Krait Tint Red
Krait Tint Yellow
@zKToh
RangedAttackTest_DW
@zUZ2h
Entrance Fountain 	2	1-3
@zYuWc
Eye Camel
Eye Celestial
Eye Chili Red
Eye Chocolate
Eye Flame
Eye Nickel
Eye Night Shade
Eye Truffle
Eye White Smoke
@zaPoW
Chatter Aetherblade 	2	4-6
@zbH3m
NavigationLinkDef 	2	2-351
NavigationNodeDef 	2	2-238
NavigationLinkDef
NavigationNodeDef
@zeapD
MapCinematic Achievement Valley Lost
@zh8IV
Quest Asura Farmer Boots
Quest Asura Farmer Coat
Quest Asura Farmer Gloves
Quest Asura Farmer Legs
Quest Asura Lower Class Boots
Quest Asura Lower Class Coat
Quest Asura Lower Class Gloves
Quest Asura Lower Class Helmet
Quest Asura Lower Class Leggings
@zpHyw
WvW Shield Generator
WvW Shield Generator Guild
@zrPvE
Jacaranda Intelligence
Lurk Jacaranda
Unlurk Jacaranda
@ztlp6
Deadeye Rifle 	2	1-4
@zxhmE
Buff Awakened Tarred
)cmobj";
    return {table, sizeof table - 1};
}

} // namespace castlemist::cschema
