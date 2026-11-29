#!/bin/sh
# Downloads the FUTO Swipe models (FUTO Model Weights License 1.0) and AOSP's English word list (Apache-2.0) into
# models/, checking each file against a known checksum.
set -eu
cd "$(dirname "$0")/.."
HF=https://huggingface.co/futo-org/futo-swipe/resolve/0a9a44bbe4d5b8aa8d1ff579ffc40d4861ae2467
AOSP="https://android.googlesource.com/platform/packages/inputmethods/LatinIME/+/refs/heads/main/dictionaries/en_US_wordlist.combined.gz?format=TEXT"
mkdir -p models
for f in honorable_sturgeon/model_fp32.pte honorable_sturgeon/metadata.json magic_macaw/model_fp32.pte \
         magic_macaw/metadata.json chosen_planarian/context_lm.pte chosen_planarian/metadata.json \
         chosen_planarian/vocab.txt scoring.json LICENSE.md; do
    if [ ! -f "models/$f" ]; then
        mkdir -p "models/$(dirname "$f")"
        curl -fsSL -o "models/$f.part" "$HF/$f" && mv "models/$f.part" "models/$f"
    fi
done
if [ ! -f models/en.combined ]; then
    curl -fsSL "$AOSP" | base64 -d | gunzip > models/en.combined.part && mv models/en.combined.part models/en.combined
fi
(cd models && sha256sum -c ../scripts/models.sha256)
