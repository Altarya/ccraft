local uiSoundPath = "./resources/sounds/ext/hl2/sound/ui/"
Sounds = {}
Sounds.hover = C.loadSound(Cstr(uiSoundPath.."buttonrollover.ogg"), false)
Sounds.click = C.loadSound(Cstr(uiSoundPath.."buttonclick.ogg"), false)
Sounds.confirm = C.loadSound(Cstr(uiSoundPath.."buttonclickrelease.ogg"), false)

function LoadGame()
    C.gameSceneList[C.MAIN_MENU].unload()
    C.gameSceneList[C.LOADING].load()
end

function quitGame()
    C.soundFree(Sounds.hover)
    C.soundFree(Sounds.click)
    C.soundFree(Sounds.confirm)
end