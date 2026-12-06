local deltaTime  =  tonumber(C.frameDeltaSec)

HUD.update(deltaTime)

local yaw = C.getCameraYaw(C.camera.direction)
HUD.setHeading(yaw)