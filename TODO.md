# ECS
- uuid4
- xxHash
- STC
# 3D Model loader
- cgltf
# World generator
- FastNoiseLite or stb_perlin
# Networking
- Mongoose
# Config system
- tomlc17
# Save system
- sqlite

# Terrain must:
- Trees
- Cave entrances on the surface
- Ravines
- Clouds (made of cloud blocks)
- Prioritise generation within camera frustrum and out from the player position instead of iterating linearly
- Be less laggy and more multithreaded
- Initial generation should happen at loading screen