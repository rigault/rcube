#!/bin/bash

for fic in . ;do
  diff $fic save2412/$fic
done
