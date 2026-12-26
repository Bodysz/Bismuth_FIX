Rename-Item -Path "build\iliashdzfork.bismuth.geode" -NewName "iliashdzfork.bismuth.zip"
Compress-Archive -Path "build\iliashdzfork.bismuth.pdb" -Update -DestinationPath "build\iliashdzfork.bismuth.zip"
Rename-Item -Path "build\iliashdzfork.bismuth.zip" -NewName "iliashdzfork.bismuth.geode"