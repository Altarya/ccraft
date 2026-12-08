## Yeah this game is basically a 3D roguelike immersive sim over a survival sandbox
# ECS
- uuid4
- xxHash
- STC
# 3D Model loader
- cgltf
- with bone support!!!
- support Blockbench models especially
# Networking
- Mongoose
- multiplayer (Singleplayer uses an integrated server)
# Config system (Blocks, entities, items and props should be toml files and not be hardcoded)
- tomlc17
# Save system
- sqlite
# Physics
- hold E to grab and move props, shift + E to drag heavy things (like VoTV)
- Player should actually stick to assemblies instead of sliding along (same for props)
- all physics should be moved into a separate tick thread(or maybe even a dedicated physics thread)
- ragdolls
# Scripting
- E interact button
- Blocks/entities/props/items should have the ability to have lua scripts attached
- said lua scripts should execute callbacks(on interact, on break, on place, on collide, etc)
- some way to automate ffi def exports from headers
# GUI
- Main menu options
- inventory (Voices of the Void 0.10/Resident Evil style) using a Pipbuck
- 1-0 hotbar
- HUD (Fallout-y)
- world seed input, name and such
- a dropdown debug console (accessed with `)
- actually make the loading screen display what the game is doing
# Sound
- dynamic reverb
- ambience
- music that plays mostly at random outside of a few specific places
- sound dampening and filtering when swimming
- block acoustics (like cloth dampening inside sound)
- echo in caves
- sounds should have more configurable parameters that can be manipulated on the fly (like pitch)
- that funny source sound lag when the game freezes (maybe)
# Terrain must:
- Trees
- Ravines
- Clouds (made of cloud blocks)
- Fix bottom of slabs being rendered when they sit atop full cubes
- fix some blocks not rendering faces on world gen and causing world holes(visual bug mostly)
- properly make it so players can't place blocks on themselves
- Aperture style esque ruins underground(science balls, test chambers)
- Aether style static terrain in the sky at very high levels (then asteroids at the top?)
- Deep dark at lower cave levels(then a hell layer, then maybe a void layer thats not empty)
- turn down amount of floating islands (and make them not all be the same shape and have trees ofc)
- floating islands should be entities so they can prevent themselves from floating out of render distance
- figure out how the fuck fluids should work on assemblies, if at all
- liquids should flow but not be infinite, using the height layer system
- Other urban/rural Wasteland ruins
# Blocks/props/items/entities
- enemies(ghouls, raiders, and such)
- crafting system of some kind(shouldn't be super involved, this isn't Vintage Story)
- break particles (a particle system in general)
- place/break block effect
- ropes
- flags/banners
# Aesthetic
- Low poly stuff, very hl1
- dark skies, heavy clouds (localised weather system)
# Misc
- portals (Portal gun) work like the game Portal ofc, but also generate portal structures ingame that can take you to random places with set addresses(Stargates basically)
- block backpacks for carrying blocks
- guns that should appear on the centre of the screen if moutheld(earth pony/pegasus and such) or be levitated by magic(unicorn/batpony)
- linux shell terminal that's programmable (but mostly used for lore dumps in ruins)
- player species selector on world create
- radiation, temperature, hunger, thirst, battery charge(flashlight and such)
- add some real (coloured) lighting
- orphaned floating blocks must split off into assemblies
- microblocks
- unicorns and bats get two 'hand' slots by default(because of levitation), earth ponies and pegasi get 1 but can get a second one later with a special piece of equipment that adds secondary levitation
- Permadeath
- Mining/crafting/sprinting will cost energy and time
- Mining things takes forever aside from the specific components you need for your vehicles
- Water bodies are not drinkable you need purified water(or a purifier which uses vehicle energy)
- Vehicles have a limited power capacity and will break down over time
- Most recipies will require machines or power tools that the player will only be able to scavenge
- Districts can only spawn a fixed amount of mobs, after the cap is hit they enter a 7 day cooldown(more than enough time for the player to starve)
- Sleeping speeds up time, leaving you vulnerable

# Trains (also do cars and such)
- Add trains, uses the assembly system but sticks to a static rail
- Train tracks generate across the world (with switches and such)

# Probably stupid
- Limb damage system
- Limbs can be lost, you are fucked
- Limbs can be regrown with hydra or you can use cybernetics. Temporarily a pegleg works too
- "Blackjack mode" you spawn naked, a cyberpony, in a random place... good luck!
- Ennervation
- Taint


# HOLY SHIT THERE IS A MEMORY LEAK IN THE TERRAINGEN CODE SOMEWHERE FUCK OH GOD NEED TO FIX IT FUCK