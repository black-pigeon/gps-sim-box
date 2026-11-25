function report=test_quantize()
% Catches wrong scales/signs, radians vs semicircles, and silent overflow.
assert(~isempty(which('gnss.gps_quantize')),'GPS broadcast quantizer is not implemented');
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
eph=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));
e=eph(1);e.af0=-3*2^-31;e.af1=7*2^-43;e.af2=-2*2^-55;e.tgd=-4*2^-31;
e.m0=-pi/2;e.omg0=pi/4;e.inc0=pi/8;e.aop=-pi/4;
e.deltan=3*pi*2^-43;e.omgdot=-100*pi*2^-43;e.idot=-9*pi*2^-43;
e.crs=-100*2^-5;e.crc=200*2^-5;e.cuc=-30*2^-29;e.cus=40*2^-29;
e.cic=-50*2^-29;e.cis=60*2^-29;e.ecc=1000*2^-33;e.sqrta=5153.5;
e.toe=518400;e.toc=518400;e.iode=45;e.iodc=301;e.ura=2.41;
e.code_l2=2;e.l2_pflag=1;e.health=5;e.fit_hours=4;
[q,back,meta]=gnss.gps_quantize(e);
want=struct('af0',-3,'af1',7,'af2',-2,'tgd',-4,'m0',-1073741824, ...
 'omg0',536870912,'inc0',268435456,'aop',-536870912,'deltan',3, ...
 'omgdot',-100,'idot',-9,'crs',-100,'crc',200,'cuc',-30,'cus',40, ...
 'cic',-50,'cis',60,'ecc',1000,'sqrta',2701918208,'toe',32400,'toc',32400, ...
 'iode',45,'iodc',301,'ura_index',1,'code_l2',2,'l2_pflag',1,'health',5);
names=fieldnames(want);
for k=1:numel(names),assert(q.(names{k})==want.(names{k}),['Wrong broadcast field: ' names{k}]);end
assert(back.m0==e.m0 && back.sqrta==e.sqrta && back.af0==e.af0);
assert(strcmp(meta.rounding,'nearest_ties_away_from_zero'));
for value=[-1.5 -0.5 0.5 1.5]
    trial=e;trial.af0=value*2^-31;got=gnss.gps_quantize(trial);
    assert(got.af0==sign(value)*ceil(abs(value)),'Half-LSB rounding convention');
end
uras=[2.4 2.400001 3.4 6144 6145 -1];expected=[0 1 1 14 15 15];
for k=1:numel(uras)
    trial=e;trial.ura=uras(k);got=gnss.gps_quantize(trial);
    assert(got.ura_index==expected(k));
end
bad=e;bad.af0=2^21*2^-31;reject(@() gnss.gps_quantize(bad));
bad=e;bad.af2=-129*2^-55;reject(@() gnss.gps_quantize(bad));
bad=e;bad.ecc=.031;reject(@() gnss.gps_quantize(bad));
bad=e;bad.sqrta=8192;reject(@() gnss.gps_quantize(bad));
bad=e;bad.omgdot=1e-9;reject(@() gnss.gps_quantize(bad));
bad=e;bad.toe=604800;reject(@() gnss.gps_quantize(bad));
bad=e;bad.toc_week=NaN;reject(@() gnss.gps_quantize(bad));
bad=e;bad.iode=45.5;reject(@() gnss.gps_quantize(bad));
bad=e;bad.iodc=302;reject(@() gnss.gps_quantize(bad));
bad=e;bad.af0=1i;reject(@() gnss.gps_quantize(bad));
bad=e;bad=rmfield(bad,'l2_pflag');reject(@() gnss.gps_quantize(bad));
max_position=0;max_clock=0;
for k=1:numel(eph)
    [~,back]=gnss.gps_quantize(eph(k));
    t=gnss.gps_time(back.week,back.toe+100);
    a=gnss.sat_state(eph(k),t);b=gnss.sat_state(back,t);
    max_position=max(max_position,norm(a.position_m-b.position_m));
    max_clock=max(max_clock,abs(a.clock_s-b.clock_s));
end
assert(max_position<0.1 && max_clock<2^-31,'Quantized fixture orbit/clock mismatch');
fprintf('Broadcast quantization: %d records, max orbit %.3g m, clock %.3g s\n',numel(eph),max_position,max_clock);
report=struct('records',numel(eph),'max_position_change_m',max_position, ...
    'max_clock_change_s',max_clock,'rounding',meta.rounding);
end

function reject(f)
failed=false;try,f();catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Invalid broadcast input accepted');
end
