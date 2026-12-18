#!/usr/bin/env python3
"""Replay the public dental-visit HTTP workflow without storage or app imports."""

from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import time
from urllib.error import HTTPError
from urllib.parse import urlsplit
from urllib.request import ProxyHandler, Request, build_opener
import uuid


class PublicClient:
    def __init__(self, base_url: str, output: Path):
        parsed = urlsplit(base_url)
        if (parsed.scheme != "http" or not parsed.hostname or parsed.username
                or parsed.password or parsed.path not in ("", "/")
                or parsed.query or parsed.fragment):
            raise ValueError("DENTOBASE_API_URL must be a plain HTTP application origin")
        self.base_url = base_url.rstrip("/")
        self.output = output
        self.output.mkdir(parents=True, exist_ok=True)
        self.events: list[dict] = []
        # No external proxy participates in an isolated local test stand.
        self.opener = build_opener(ProxyHandler({}))

    def save(self) -> None:
        (self.output / "http-replay.json").write_text(
            json.dumps(self.events, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    def request(self, method: str, path: str, body: dict | None = None,
                expected_status: int = 200, raw_body: bytes | None = None) -> dict:
        payload = (json.dumps(body).encode("utf-8") if body is not None else raw_body)
        event = {"method": method, "path": path, "request": body,
                 "started_at": time.time()}
        if raw_body is not None:
            event["raw_request"] = raw_body.decode("utf-8", errors="replace")
        request = Request(self.base_url + path, data=payload, method=method,
                          headers={"Content-Type": "application/json",
                                   "Accept": "application/json"})
        try:
            try:
                response = self.opener.open(request, timeout=15)
            except HTTPError as exc:
                response = exc
            with response:
                event["status"] = response.status
                raw_response = response.read().decode("utf-8")
                event["raw_response"] = raw_response
                if response.headers.get_content_type() != "application/json":
                    raise AssertionError(f"{method} {path}: expected application/json")
                data = json.loads(raw_response)
                event["response"] = data
            if event["status"] != expected_status:
                raise AssertionError(f"{method} {path}: expected {expected_status}, "
                                     f"received {event['status']}: {raw_response}")
            return data
        except BaseException as exc:
            event["error"] = str(exc)
            raise
        finally:
            event["finished_at"] = time.time()
            self.events.append(event)
            self.save()
            print(json.dumps(event, ensure_ascii=False), flush=True)

    def get(self, path: str, expected_status: int = 200) -> dict:
        return self.request("GET", path, expected_status=expected_status)

    def post(self, path: str, body: dict, expected_status: int = 201) -> dict:
        return self.request("POST", path, body, expected_status)


def require(actual: object, expected: object, description: str) -> None:
    if actual != expected:
        raise AssertionError(f"{description}: expected {expected!r}, received {actual!r}")


def replay(client: PublicClient) -> None:
    require(client.get("/health")["status"], "ok", "Application health")
    clinic = client.post("/api/clinics", {"address": "Lab2 HTTP demonstration clinic"})
    require(client.get("/api/clinics/" + clinic["id"]), clinic, "Clinic read")
    doctor = client.post("/api/doctors", {"specialty": "THERAPIST", "clinicIds": [clinic["id"]]})
    require(client.get("/api/doctors/" + doctor["id"])["clinicIds"], [clinic["id"]], "Doctor clinics")
    technician = client.post("/api/technicians", {"fullName": "HTTP demonstration technician",
                                                "clinicId": clinic["id"]})
    equipment = client.post("/api/equipment", {"model": "HTTP panoramic X-Ray", "clinicId": clinic["id"]})
    image_type = client.post("/api/image-types", {"name": "HTTP panoramic " + uuid.uuid4().hex})
    require(client.get("/api/technicians/" + technician["id"]), technician, "Technician read")
    require(client.get("/api/equipment/" + equipment["id"]), equipment, "Equipment read")
    require(client.get("/api/image-types/" + image_type["id"]), image_type, "Image type read")

    patient_name = "O'Brien Demo Patient (Lab2 HTTP traffic patient)"
    patient = client.post("/api/patients", {"fullName": patient_name, "birthDate": "1990-05-17"})
    require(client.get("/api/patients/" + patient["id"])["fullName"], patient_name, "Patient read")
    record = client.post("/api/medical-records", {"patientId": patient["id"],
                                                "notes": "Initial dental examination"})
    stored_record = client.get("/api/medical-records/" + record["id"])
    require(stored_record["patientId"], patient["id"], "Medical record patient")
    require(stored_record["isActive"], True, "Active medical record")

    image_hex = "0001ff275cab"
    image = client.post("/api/images", {"imageHex": image_hex, "patientId": patient["id"],
                                       "techId": technician["id"], "equipId": equipment["id"],
                                       "typeId": image_type["id"]})
    stored_image = client.get("/api/images/" + image["id"])
    require(stored_image["imageHex"], image_hex, "Binary image round trip")
    require(stored_image["patientId"], patient["id"], "Image patient")
    diagnosis_body = {"text": "Caries detected; treatment scheduled",
                      "imageId": image["id"], "doctorId": doctor["id"]}
    diagnosis = client.post("/api/diagnoses", diagnosis_body)
    stored_diagnosis = client.get("/api/diagnoses/" + diagnosis["id"])
    for field, expected in (("text", diagnosis_body["text"]), ("imageId", image["id"]),
                            ("doctorId", doctor["id"]), ("medicalRecordId", record["id"])):
        require(stored_diagnosis[field], expected, "Diagnosis " + field)

    require(client.post("/api/diagnoses", diagnosis_body, 409)["error"]["code"], "conflict", "Duplicate error")
    missing_path = "/api/patients/00000000-0000-4000-8000-000000000001"
    require(client.get(missing_path, 404)["error"]["code"], "not_found", "Missing patient error")
    malformed = client.request("POST", "/api/patients", expected_status=400, raw_body=b'{"fullName":')
    require(malformed["error"]["code"], "invalid_request", "Malformed JSON error")
    invalid = client.post("/api/patients", {"fullName": "", "birthDate": "1990-05-17"}, 400)
    require(invalid["error"]["code"], "invalid_request", "Invalid patient error")
    require(client.get("/api/diagnoses/" + diagnosis["id"])["text"], diagnosis_body["text"], "Diagnosis unchanged")
    require(client.get("/api/patients/" + patient["id"])["fullName"], patient_name, "Patient unchanged")

    # A unique final request lets the capture process wait for this entire flow.
    final_path = "/health?trace=LAB2_HTTP_REPLAY_OK_" + uuid.uuid4().hex
    require(client.get(final_path)["status"], "ok", "Final application health")
    (client.output / "final-request.txt").write_text(final_path + "\n", encoding="utf-8")
    (client.output / "replay-success.json").write_text(json.dumps({
        "status": "passed", "requests": len(client.events), "final_path": final_path,
        "patient_id": patient["id"], "image_id": image["id"], "diagnosis_id": diagnosis["id"],
        "marker": "LAB2_HTTP_REPLAY_OK",
    }, indent=2) + "\n", encoding="utf-8")
    print("LAB2_HTTP_REPLAY_OK", flush=True)


def main() -> int:
    base_url = os.environ.get("DENTOBASE_API_URL")
    if not base_url:
        print("Set DENTOBASE_API_URL to the independently running application", file=sys.stderr)
        return 2
    output = Path(os.environ.get("DENTOBASE_ARTIFACTS", "/artifacts")) / "traffic"
    try:
        replay(PublicClient(base_url, output))
    except Exception as exc:
        print(f"HTTP replay failed: {exc}", file=sys.stderr, flush=True)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
