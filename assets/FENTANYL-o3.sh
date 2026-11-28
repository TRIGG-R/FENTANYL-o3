#!/bin/bash
# FENTANYL-o3 (ACID 303 x2) - lanceur pour ROCKNIX
cd "$(dirname "$0")/acid303" || exit 1
chmod +x ./acid303
./acid303 > log.txt 2>&1
