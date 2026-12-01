#!/bin/bash

## Language servers for the editor's code editors (Shader Editor, Sources)
Resources/Tools/LanguageServers/Fetch.sh

## Clone problematic repos

exec git clone https://github.com/Anythingsoup01/ImGuizmo vendor/ImGuizmo

mkdir build; cd build; cmake ..; cmake -DCMAKE_BUILD_TYPE=Release.; cmake --build . -j 10;
