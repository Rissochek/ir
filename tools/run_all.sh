#!/bin/sh
set -eu

cd "$(dirname "$0")/.."

echo "== 1. сборка =="
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j8

echo "== 2. автотесты (лаба 17) =="
ctest --test-dir build --output-on-failure

echo "== 3. корпус =="
if [ ! -f corpus/econ/documents.jsonl ]; then
    echo "нет corpus/econ/documents.jsonl — соберите корпус (см. cmd.md)" >&2
    exit 1
fi
docs=$(wc -l < corpus/econ/documents.jsonl | tr -d ' ')
echo "документов: $docs"

echo "== 4. несжатый индекс (лаба 07) =="
rm -rf data/econ/index_raw data/econ/work_raw
./build/ir_cli index corpus/econ/documents.jsonl data/econ/index_raw --work data/econ/work_raw

echo "== 5. индекс со сжатием VByte (лаба 11) =="
rm -rf data/econ/index_vbyte data/econ/work_vbyte
./build/ir_cli index corpus/econ/documents.jsonl data/econ/index_vbyte --work data/econ/work_vbyte --compressed

echo "== 6. индекс со стеммингом (лаба 04) =="
rm -rf data/econ/index_stem data/econ/work_stem
./build/ir_cli index corpus/econ/documents.jsonl data/econ/index_stem --work data/econ/work_stem --stem

echo "== 7. нормы документов для TF-IDF (лаба 13) =="
./build/ir_cli norms data/econ/index_raw
./build/ir_cli norms data/econ/index_vbyte
./build/ir_cli norms data/econ/index_stem

echo "== 8. срез корпуса и закон Ципфа (лаба 05) =="
python3 tools/make_clip.py --corpus corpus/econ/documents.jsonl \
    --out corpus/corpus.txt --documents 200
./build/ir_cli zipf corpus/econ/documents.jsonl --svg reports/zipf.svg \
    --rank-from 1 --rank-to 100000

echo "== 9. контрольные запросы (лаба 08 и 13) =="
./build/ir_cli search data/econ/index_raw "инфляционное && таргетирование" --limit 3
./build/ir_cli rank data/econ/index_raw "гиперинфляция" --limit 3

echo "== 10. замеры для отчёта =="
python3 tools/measure.py --corpus corpus/econ/documents.jsonl \
    --out data/econ/index_raw --out-compressed data/econ/index_vbyte

echo "готово; сводка замеров: data/measurements.jsonl"
