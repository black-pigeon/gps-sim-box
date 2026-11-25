function test_orbit()
% Independent C orbit implementation and real RINEX fixture guard signs,
% field offsets, clock correction, velocity derivatives and week handling.
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
fixture=fullfile(root,'reference','gps-sdr-sim','brdc0010.22n');
ref=jsondecode(fileread(fullfile(root,'build','reference','gps-reference.json')));
eph=gnss.read_rinex_nav(fixture);
assert(numel(eph)>32, 'RINEX reader discarded epochs');
max_position=0; max_velocity=0; max_clock=0;
for k=1:32
    assert(isequal(gnss.gps_ca(k),reshape(uint8(ref.ca{k}-'0'),1,[])), 'Full-period C/A mismatch');
end
for k=1:numel(ref.states)
    want=ref.states(k);
    ix=find([eph.svid]==want.svid,1,'first');
    assert(~isempty(ix));
    state=gnss.sat_state(eph(ix),gnss.gps_time(want.week,want.tow));
    dp=norm(state.position_m(:)-want.position(:));
    dv=norm(state.velocity_mps(:)-want.velocity(:));
    dc=abs(state.clock_s-want.clock_s);
    assert(dp<0.1, 'Satellite position exceeds 0.1 m reference tolerance');
    assert(dv<1e-4, 'Satellite velocity mismatch');
    assert(dc<1e-11, 'Satellite clock mismatch');
    max_position=max(max_position,dp); max_velocity=max(max_velocity,dv); max_clock=max(max_clock,dc);
end
e=eph(1);
state=gnss.sat_state(e,gnss.gps_time(e.week,e.toe+100));
before=gnss.sat_state(e,gnss.gps_time(e.week,e.toe+99.99));
after=gnss.sat_state(e,gnss.gps_time(e.week,e.toe+100.01));
assert(norm((after.position_m-before.position_m)/0.02-state.velocity_mps)<0.001);
must_fail(@() gnss.sat_state(e,gnss.gps_time(e.week+1,e.toe)));
fprintf('Orbit reference: %d states, max position %.3g m, velocity %.3g m/s, clock %.3g s\n', ...
    numel(ref.states),max_position,max_velocity,max_clock);
out=fullfile(root,'artifacts','m1'); if ~exist(out,'dir'),mkdir(out);end
report=struct('states',numel(ref.states),'max_position_m',max_position, ...
    'max_velocity_mps',max_velocity,'max_clock_s',max_clock,'reference',ref.provenance);
fid=fopen(fullfile(out,'gps-model-comparison.json'),'w');
assert(fid>=0); cleanup=onCleanup(@() fclose(fid));
fprintf(fid,'%s\n',jsonencode(report));
end

function must_fail(f)
failed=false;
try,f();catch e,failed=startsWith(e.identifier,'gnss:');end
assert(failed,'Invalid ephemeris/time accepted');
end
