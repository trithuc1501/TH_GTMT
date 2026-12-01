-- Run this in Supabase SQL Editor to create the cloud table & policies
CREATE TABLE IF NOT EXISTS public.measurements (
  id BIGINT GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
  device_id TEXT NOT NULL,
  seq INTEGER NOT NULL,
  recorded_at TIMESTAMPTZ NOT NULL,
  temp_c DOUBLE PRECISION NOT NULL,
  humidity DOUBLE PRECISION NOT NULL,
  pressure_hpa DOUBLE PRECISION NOT NULL,
  temp_bmp_c DOUBLE PRECISION NOT NULL,
  filter_mode INTEGER NOT NULL DEFAULT 2,
  sample_ms INTEGER NOT NULL DEFAULT 1000,
  data_source TEXT NOT NULL DEFAULT 'REAL',
  created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
  CONSTRAINT uq_device_seq_time UNIQUE (device_id, recorded_at, seq)
);

-- Enable Row Level Security with anon insert/select for project demo
ALTER TABLE public.measurements ENABLE ROW LEVEL SECURITY;

CREATE POLICY "Allow anon insert measurements"
ON public.measurements FOR INSERT
TO anon
WITH CHECK (true);

CREATE POLICY "Allow anon select measurements"
ON public.measurements FOR SELECT
TO anon
USING (true);
