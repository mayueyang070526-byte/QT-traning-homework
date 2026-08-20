import numpy as np
from PIL import Image
from facenet_pytorch import MTCNN
import onnxruntime as ort
import requests
import io

# ====== 1️⃣ Setup detector (MTCNN) ======
mtcnn = MTCNN(keep_all=True, device="cpu")

# ====== 2️⃣ Load FaceNet ONNX ======
session = ort.InferenceSession("facenet.onnx", providers=["CPUExecutionProvider"])
input_name = session.get_inputs()[0].name
output_name = session.get_outputs()[0].name

# ====== 3️⃣ Load test image dari file lokal ======
image_path = "sample.jpg"  # ganti sesuai nama file kamu
image = Image.open(image_path).convert("RGB")


# ====== 4️⃣ Deteksi semua wajah ======
boxes, _ = mtcnn.detect(image)
if boxes is None:
    print("❌ Tidak ada wajah terdeteksi.")
    exit()

print(f"✅ Wajah terdeteksi: {len(boxes)}")

results = []
for i, box in enumerate(boxes):
    x1, y1, x2, y2 = [int(b) for b in box]
    face_crop = image.crop((x1, y1, x2, y2)).resize((160, 160))

    # Normalisasi ke [-1, 1]
    img = np.array(face_crop).astype(np.float32) / 255.0
    img = (img - 0.5) / 0.5
    img = np.transpose(img, (2, 0, 1))[np.newaxis, :]

    # ====== 5️⃣ Inference ONNX ======
    embedding = session.run([output_name], {input_name: img})[0][0]
    results.append({
        "face_id": i + 1,
        "bbox": [x1, y1, x2, y2],
        "embedding_preview": embedding[:5].tolist()  # potong biar ringkas
    })

# ====== 6️⃣ Tampilkan hasil ======
import json
print(json.dumps({"faces_detected": len(results), "embeddings": results}, indent=2))
