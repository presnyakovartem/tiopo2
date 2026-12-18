-- This marker grants cleanup permission only inside the disposable test stand.
CREATE TABLE lab2_safety_marker (run_id text NOT NULL PRIMARY KEY);
INSERT INTO lab2_safety_marker VALUES (:'run_id');

-- Nonempty baseline proves restore preserves pre-test data, not just empty tables.
CREATE TABLE lab2_baseline_notes (id integer PRIMARY KEY, note text NOT NULL);
INSERT INTO lab2_baseline_notes VALUES (1, 'Preserve this row across every test stage');
