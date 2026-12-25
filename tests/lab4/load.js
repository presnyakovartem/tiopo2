import http from 'k6/http';
import { check, randomSeed, sleep } from 'k6';
import execution from 'k6/execution';
import { Counter, Gauge, Rate, Trend } from 'k6/metrics';

// One independently deployed HTTP application is the only client dependency.
// Configuration is prepared by run.py; setup and every assertion use public HTTP.
const config = JSON.parse(open(__ENV.LAB4_SCENARIO_FILE || '/config/scenario.json'));
const baseURL = String(config.base_url || 'http://app:8080').replace(/\/$/, '');
const stages = config.stages;
if (!Array.isArray(stages) || stages.length === 0 || !/^[a-z0-9_-]+$/.test(config.name || '')) {
  throw new Error('A named scenario with nonempty stages is required');
}
for (const stage of stages) {
  if (!/^[a-z0-9_]+$/.test(stage.phase || '') || !(stage.duration_seconds > 0)
      || !Number.isInteger(stage.target) || stage.target < 0 || stage.target > 2000) {
    throw new Error('Each stage needs phase, positive duration_seconds and target 0..2000');
  }
}
if (![0, 10, 20].includes(config.error_percent || 0)) {
  throw new Error('error_percent must be 0, 10 or 20');
}
const imageBytes = config.image_bytes || 8192;
if (!Number.isInteger(imageBytes) || imageBytes < 1 || imageBytes > 32768) {
  throw new Error('image_bytes must be 1..32768');
}
function syntheticImageHex(length) {
  // Test data only: avoid a short repeated pattern that PostgreSQL TOAST can
  // compress almost completely. Each VU prepares its payload once during init,
  // outside HTTP timing. This small PRNG is not used for security or identifiers.
  const vu = typeof __VU === 'number' ? __VU : 0;
  let state = (((config.seed || 2026) ^ ((vu + 1) * 2654435761)) >>> 0) || 1;
  const digits = '0123456789abcdef';
  let result = '';
  for (let index = 0; index < length; index += 1) {
    state ^= state << 13;
    state ^= state >>> 17;
    state ^= state << 5;
    const byte = state >>> 24;
    result += digits[byte >>> 4] + digits[byte & 15];
  }
  return result;
}
const imageHex = syntheticImageHex(imageBytes);
const expectedCallbacks = {};
for (const status of [200, 201, 400, 404, 409]) expectedCallbacks[status] = http.expectedStatuses(status);

const requests = new Counter('lab4_requests');
const httpAttempts = new Counter('lab4_http_attempts');
const requestDuration = new Trend('lab4_request_duration', true);
const roundTripDuration = new Trend('lab4_round_trip_duration', true);
const unexpectedError = new Rate('lab4_unexpected_error');
const errorAttempts = new Counter('lab4_error_attempts');
const expectedRejections = new Counter('lab4_expected_rejections');
const journeysStarted = new Counter('lab4_journeys_started');
const journeys = new Counter('lab4_journeys');
const journeyDuration = new Trend('lab4_journey_duration', true);
const journeyCompletion = new Rate('lab4_journey_completed');
const loadStartTime = new Gauge('lab4_load_start_time');
const configuredErrorPercent = new Gauge('lab4_configured_error_percent');

const scenarioOptions = {};
scenarioOptions[config.name] = {
  executor: 'ramping-vus',
  startVUs: config.start_vus || 1,
  stages: stages.map((stage) => ({ duration: `${stage.duration_seconds}s`, target: stage.target })),
  gracefulRampDown: `${config.graceful_ramp_down_seconds === undefined ? 5 : config.graceful_ramp_down_seconds}s`,
  gracefulStop: `${config.graceful_stop_seconds || 5}s`,
};

export const options = {
  scenarios: scenarioOptions,
  setupTimeout: '60s',
  teardownTimeout: '10s',
  maxRedirects: 0,
  // Omit URL and dynamic object identifiers to keep the time series bounded.
  systemTags: ['status', 'method', 'name', 'scenario', 'expected_response', 'error_code'],
  summaryTrendStats: ['min', 'med', 'p(75)', 'p(90)', 'p(95)', 'p(99)', 'max', 'count'],
};

function currentStage() {
  const elapsed = Math.max(0, (Date.now() - execution.scenario.startTime) / 1000);
  let boundary = 0;
  for (const stage of stages) {
    boundary += stage.duration_seconds;
    if (elapsed < boundary) return stage;
  }
  return { phase: 'finished', role: 'finished' };
}

function phaseTags(stage) {
  return { scenario: config.name, phase: stage.phase, role: stage.role || stage.phase };
}

function parseJSON(response) {
  try { return response.json(); } catch (_) { return null; }
}

function isObject(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function hasID(value) {
  return isObject(value) && typeof value.id === 'string'
    && /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/.test(value.id);
}

// The authoritative per-request event is emitted AFTER the response, so it can
// carry the actual outcome. Its milliseconds equal k6 Response.timings.duration:
// sending + waiting + receiving, excluding initial DNS/TCP connection setup.
// The separate round-trip metric also includes client connection/wait overhead.
function request(method, path, operation, payload, expectedStatus, contract, errorKind = 'normal', stage = null, raw = false) {
  const tags = Object.assign(phaseTags(stage || currentStage()), {
    operation,
    error_kind: errorKind,
    expected_status: String(expectedStatus),
  });
  const started = Date.now();
  httpAttempts.add(1, tags);
  const response = http.request(method, baseURL + path,
    payload === null ? null : (raw ? payload : JSON.stringify(payload)), {
      headers: { 'Content-Type': 'application/json', Accept: 'application/json' },
      timeout: `${config.request_timeout_seconds || 3}s`,
      redirects: 0,
      tags: Object.assign({ name: operation }, tags),
      responseCallback: expectedCallbacks[expectedStatus],
    });
  const fullDuration = Math.max(0, Date.now() - started);
  const value = parseJSON(response);
  const valid = response.status === expectedStatus && isObject(value)
    && (!contract || contract(value));
  const outcome = valid ? (errorKind === 'expected' ? 'expected_rejection' : 'success') : 'unexpected_failure';
  const finalTags = Object.assign({}, tags, { outcome, status: String(response.status) });
  requestDuration.add(response.timings.duration, finalTags);
  roundTripDuration.add(fullDuration, finalTags);
  requests.add(1, finalTags);
  unexpectedError.add(!valid, finalTags);
  if (errorKind === 'expected') {
    errorAttempts.add(1, finalTags);
    if (valid) expectedRejections.add(1, finalTags);
  }
  check(response, { 'HTTP status and JSON contract match expectation': () => valid }, finalTags);
  return { valid, value };
}

function required(result) {
  if (!result.valid || !hasID(result.value)) throw new Error('Journey dependency unavailable');
  return result.value;
}

function get(path, operation, contract, stage = null) {
  return request('GET', path, operation, null, 200, contract || hasID, 'normal', stage);
}

function post(path, operation, payload, contract = hasID, stage = null) {
  return request('POST', path, operation, payload, 201, contract, 'normal', stage);
}

function errorContract(code) {
  return (value) => isObject(value.error) && value.error.code === code;
}

export function setup() {
  const stage = { phase: 'setup', role: 'setup' };
  const health = request('GET', '/health', 'setup_health', null, 200,
    (value) => value.status === 'ok', 'normal', stage);
  if (!health.valid) throw new Error('Application health failed during setup');
  const run = String(config.run_id || 'lab4').slice(0, 40);
  const clinic = required(post('/api/clinics', 'setup_clinic', { address: `Lab4 clinic ${run}` }, hasID, stage));
  const doctor = required(post('/api/doctors', 'setup_doctor', {
    specialty: 'THERAPIST', clinicIds: [clinic.id],
  }, hasID, stage));
  const technician = required(post('/api/technicians', 'setup_technician', {
    fullName: 'Lab4 technician', clinicId: clinic.id,
  }, hasID, stage));
  const equipment = required(post('/api/equipment', 'setup_equipment', {
    model: 'Lab4 panoramic X-Ray', clinicId: clinic.id,
  }, hasID, stage));
  const imageType = required(post('/api/image-types', 'setup_image_type', {
    name: `Lab4 type ${run}`,
  }, hasID, stage));
  return { clinic, doctor, technician, equipment, imageType };
}

export default function (shared) {
  if (__ITER === 0) {
    randomSeed((config.seed || 2026) + execution.vu.idInTest * 1009);
    loadStartTime.add(execution.scenario.startTime / 1000, { scenario: config.name });
  }
  const initialStage = currentStage();
  const initialTags = phaseTags(initialStage);
  configuredErrorPercent.add(config.error_percent || 0, initialTags);
  journeysStarted.add(1, initialTags);
  const started = Date.now();
  let completed = false;
  try {
    // A complete visit makes exactly 20 HTTP requests. Wrong-operation scenarios
    // replace 2 or 4 final optional reads, preserving the mandatory dental visit.
    required(get(`/api/clinics/${shared.clinic.id}`, 'open_clinic', (value) => value.id === shared.clinic.id));
    required(get(`/api/doctors/${shared.doctor.id}`, 'select_doctor', (value) => value.id === shared.doctor.id));
    required(get(`/api/technicians/${shared.technician.id}`, 'select_technician'));
    required(get(`/api/equipment/${shared.equipment.id}`, 'select_equipment'));
    required(get(`/api/image-types/${shared.imageType.id}`, 'select_image_type'));
    const patient = required(post('/api/patients', 'register_patient', {
      fullName: `Lab4 ${config.run_id || 'visit'} VU${execution.vu.idInTest} visit${__ITER}`,
      birthDate: '1990-05-17',
    }));
    required(get(`/api/patients/${patient.id}`, 'read_patient', (value) => value.id === patient.id));
    const record = required(post('/api/medical-records', 'create_record', {
      patientId: patient.id, notes: 'Lab4 scheduled dental examination',
    }));
    required(get(`/api/medical-records/${record.id}`, 'read_record',
      (value) => value.id === record.id && value.patientId === patient.id && value.isActive === true));
    const image = required(post('/api/images', 'upload_image', {
      imageHex, patientId: patient.id, techId: shared.technician.id,
      equipId: shared.equipment.id, typeId: shared.imageType.id,
    }));
    required(get(`/api/images/${image.id}`, 'read_image',
      (value) => value.id === image.id && value.patientId === patient.id && value.imageHex === imageHex));
    const diagnosisBody = { text: 'Lab4 diagnosis: follow-up examination', imageId: image.id, doctorId: shared.doctor.id };
    const diagnosis = required(post('/api/diagnoses', 'create_diagnosis', diagnosisBody));
    required(get(`/api/diagnoses/${diagnosis.id}`, 'read_diagnosis',
      (value) => value.id === diagnosis.id && value.imageId === image.id && value.medicalRecordId === record.id));
    required(get(`/api/patients/${patient.id}`, 'review_patient'));
    required(get(`/api/medical-records/${record.id}`, 'review_record'));
    required(get(`/api/images/${image.id}`, 'review_image'));
    const errorPercent = config.error_percent || 0;
    if (errorPercent >= 10) {
      const missing = request('GET', '/api/patients/00000000-0000-4000-8000-000000000001',
        'error_missing_patient', null, 404, errorContract('not_found'), 'expected');
      const malformed = request('POST', '/api/patients', 'error_malformed_json', '{"fullName":',
        400, errorContract('invalid_request'), 'expected', null, true);
      if (!missing.valid || !malformed.valid) throw new Error('Expected validation contract failed');
    } else {
      required(get(`/api/diagnoses/${diagnosis.id}`, 'confirm_diagnosis'));
      required(get(`/api/clinics/${shared.clinic.id}`, 'revisit_clinic'));
    }
    if (errorPercent === 20) {
      const invalid = request('POST', '/api/patients', 'error_invalid_patient',
        { fullName: '', birthDate: '1990-05-17' }, 400, errorContract('invalid_request'), 'expected');
      const duplicate = request('POST', '/api/diagnoses', 'error_duplicate_diagnosis', diagnosisBody,
        409, errorContract('conflict'), 'expected');
      if (!invalid.valid || !duplicate.valid) throw new Error('Expected rejection contract failed');
    } else {
      required(get(`/api/doctors/${shared.doctor.id}`, 'revisit_doctor'));
      required(get(`/api/patients/${patient.id}`, 'finish_patient'));
    }
    completed = true;
  } catch (_) {
    // Request-level failures already carry the actual outcome. Stop dependent
    // steps rather than manufacture invalid IDs or flood the log with timeouts.
  } finally {
    const finalTags = Object.assign({}, initialTags, { outcome: completed ? 'success' : 'failure' });
    journeyDuration.add(Math.max(0, Date.now() - started), finalTags);
    journeys.add(1, finalTags);
    journeyCompletion.add(completed, initialTags);
    // The user pauses after finishing or abandoning a visit; think time is not
    // counted in the journey latency, but it limits the offered user workload.
    const minimum = config.think_min_seconds === undefined ? 0.2 : config.think_min_seconds;
    const maximum = config.think_max_seconds === undefined ? 0.6 : config.think_max_seconds;
    sleep(minimum + Math.random() * Math.max(0, maximum - minimum));
  }
}

export function handleSummary(data) {
  data.lab4 = {
    scenario: config.name, profile: config.profile, run_id: config.run_id,
    requests_per_completed_journey: 20,
    configured_error_percent: config.error_percent || 0,
    expected_errors_per_completed_journey: (config.error_percent || 0) / 5,
    error_ratio_scope: 'exact for completed 20-request journeys; actual attempted ratio is reported separately',
    request_latency_definition: 'k6 Response.timings.duration: sending + waiting + receiving, milliseconds',
    round_trip_latency_definition: 'client wall time around HTTP request, including connection setup, milliseconds',
    phase_definition: 'phase at HTTP request start; metric timestamp is response completion',
    interruption_accounting: 'lab4_http_attempts is emitted before HTTP; lab4_requests and latency only after return. Their gap exposes unfinished or cancelled calls without fabricated latency values.',
    authentication: 'the existing application has no login/session API; no fake authentication is introduced',
    image_bytes: imageBytes,
    image_payload: 'deterministic synthetic pseudo-random bytes prepared once per VU; not a clinical image',
    stages,
  };
  return {
    '/artifacts/k6-summary.json': JSON.stringify(data, null, 2),
    stdout: JSON.stringify({ scenario: config.name, profile: config.profile, summary: '/artifacts/k6-summary.json' }) + '\n',
  };
}
