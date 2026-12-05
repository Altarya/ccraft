print("This is a test")
C.testPrint(Ccast("char *", "This is test 2"))
local uiSoundPath = "./resources/sounds/ext/hl2/sound/ui/"
Sounds = {}
Sounds.hover = C.loadSound(uiSoundPath.."buttonrollover.ogg", false)
Sounds.click = C.loadSound(uiSoundPath.."buttonclick.ogg", false)
Sounds.confirm = C.loadSound(uiSoundPath.."buttonclickrelease.ogg", false)

function LoadGame()
    C.gameSceneList[C.MAIN_MENU].unload()
    C.gameSceneList[C.LOADING].load()
end

function quitGame()
    C.soundFree(Sounds.hover)
    C.soundFree(Sounds.click)
    C.soundFree(Sounds.confirm)
end