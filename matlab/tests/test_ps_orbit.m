function report=test_ps_orbit()
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
x=jsondecode(fileread(fullfile(root,'build/reference/ps-orbit.json')));
e=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));
keys=fieldnames(x.records);max_record=0;
assert(numel(e)==numel(x.records));
for k=1:numel(e)
    [~,q]=gnss.gps_quantize(e(k));
    for j=1:numel(keys)
        name=keys{j};scale=max(1,abs(e(k).(name)));
        assert(abs(x.records(k).(name)-e(k).(name))<=8*eps(scale),name);
        assert(abs(x.quantized(k).(name)-q.(name))<=8*eps(max(1,abs(q.(name)))),name);
        max_record=max(max_record,abs(x.records(k).(name)-e(k).(name)));
    end
end
position=0;velocity=0;clock=0;drift=0;
for k=1:numel(x.states)
    v=x.states(k);record=e(find([e.svid]==v.svid,1));
    s=gnss.sat_state(record,gnss.gps_time(v.week,v.tow));
    position=max(position,norm(s.position_m-v.position));velocity=max(velocity,norm(s.velocity_mps-v.velocity));
    clock=max(clock,abs(s.clock_s-v.clock_s));drift=max(drift,abs(s.clock_drift_sps-v.clock_drift_sps));
end
assert(position<1e-6 && velocity<1e-9 && clock<1e-15 && drift<1e-18);
range=0;rate=0;signal=0;
for k=1:numel(x.ranges)
    v=x.ranges(k);[~,record]=gnss.gps_quantize(e(find([e.svid]==v.svid,1)));
    r=gnss.range_model(record,gnss.gps_time(v.week,v.tow),[6378137;0;0],[1;-2;.5]);
    range=max(range,abs(r.pseudorange_m-v.pseudorange_m));rate=max(rate,abs(r.pseudorange_rate_mps-v.rate_mps));
    signal=max(signal,abs((r.signal_time.week-v.signal_week)*604800+r.signal_time.tow-v.signal_tow));
    assert(abs(r.doppler_hz-v.doppler_hz)<1e-4 && abs(r.code_hz-v.code_hz)<1e-6);
end
assert(range<1e-6 && rate<1e-5 && signal<1e-9);
report=struct('records',numel(e),'states',numel(x.states),'ranges',numel(x.ranges), ...
    'max_record_difference',max_record,'max_position_m',position,'max_velocity_mps',velocity, ...
    'max_clock_s',clock,'max_clock_drift_sps',drift,'max_pseudorange_m',range,'max_rate_mps',rate,'max_signal_time_s',signal);
fprintf('PS orbit: %d RINEX/readback records, %d states and %d ranges match MATLAB\n',numel(e),numel(x.states),numel(x.ranges));
end
