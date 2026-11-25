function report=test_lnav_ephemeris()
% Catches split-field positions, transmission week/HOW, flag and chain errors.
assert(~isempty(which('gnss.gps_lnav_ephemeris')),'LNAV SF1-3 generator is not implemented');
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
ref=jsondecode(fileread(fullfile(root,'build/reference/gps-reference.json')));
eph=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));e=eph(1);
e.week=2190;e.toc_week=2190;e.toe=518400;e.toc=518400;e.iode=45;e.iodc=301;
e.code_l2=2;e.l2_pflag=0;e.health=0;e.ura=2.4;
e.af0=-3*2^-31;e.af1=7*2^-43;e.af2=-2*2^-55;e.tgd=-4*2^-31;
e.m0=-pi/2;e.omg0=pi/4;e.inc0=pi/8;e.aop=-pi/4;
e.deltan=3*pi*2^-43;e.omgdot=-100*pi*2^-43;e.idot=-9*pi*2^-43;
e.crs=-100*2^-5;e.crc=200*2^-5;e.cuc=-30*2^-29;e.cus=40*2^-29;
e.cic=-50*2^-29;e.cis=60*2^-29;e.ecc=1000*2^-33;e.sqrta=5153.5;
opts=struct('fit_flag',0,'aodo',0,'alert',0,'anti_spoof',0,'integrity',0);
t=gnss.gps_time(2190,518400);
for previous=0:3
    [words,next,data]=gnss.gps_lnav_ephemeris(e,t,opts,previous);
    assert(isequal(size(words),[3 10]) && next==0);
    reference=double(ref.ephemeris_payloads);
    % Reference leaves transmission WN/HOW blank and source termination bits unsolved.
    for sf=1:3
        assert(data(sf,1)==reference(sf,1));
        for w=3:10
            actual=double(data(sf,w));want=reference(sf,w);
            if sf==1 && w==3,actual=mod(actual,2^14);want=mod(want,2^14);end
            if w==10,actual=floor(actual/4);want=floor(want/4);end
            assert(actual==want,sprintf('C field packing: sf=%d word=%d actual=%X reference=%X',sf,w,actual,want));
        end
        assert(bitshift(data(sf,2),-7)==uint32(86400+sf),'HOW must label next subframe');
        assert(bitand(bitshift(data(sf,2),-2),uint32(7))==sf,'Wrong subframe ID');
    end
    assert(bitshift(data(1,3),-14)==uint32(142),'Transmission WN modulo1024');
    state=previous;
    for sf=1:3
        for w=1:10
            [payload,state]=gnss.gps_lnav_decode(words(sf,w),state);
            assert(payload==data(sf,w));
            if w==2 || w==10,assert(state==0,'HOW/final word must terminate parity state');end
        end
    end
end
% A full-week reference epoch may precede the transmission week.
e.week=2190;e.toc_week=2190;e.toe=604784;e.toc=604784;
[~,~,data]=gnss.gps_lnav_ephemeris(e,gnss.gps_time(2191,0),opts,0);
assert(bitshift(data(1,3),-14)==143 && bitshift(data(1,2),-7)==1);
opts.alert=1;opts.anti_spoof=1;opts.integrity=1;opts.fit_flag=1;opts.aodo=17;e.l2_pflag=1;
[~,~,data]=gnss.gps_lnav_ephemeris(e,gnss.gps_time(2191,0),opts,0);
assert(bitget(data(1,1),2)==1 && bitget(data(1,4),24)==1);
assert(bitget(data(1,2),7)==1 && bitget(data(1,2),6)==1);
assert(bitget(data(2,10),8)==1 && bitand(bitshift(data(2,10),-2),uint32(31))==17);
reject(@() gnss.gps_lnav_ephemeris(e,gnss.gps_time(2191,6),opts,0));
reject(@() gnss.gps_lnav_ephemeris(e,gnss.gps_time(2192,0),opts,0));
opts.aodo=32;reject(@() gnss.gps_lnav_ephemeris(e,gnss.gps_time(2191,0),opts,0));
opts=rmfield(opts,'aodo');reject(@() gnss.gps_lnav_ephemeris(e,gnss.gps_time(2191,0),opts,0));
fprintf('LNAV SF1-3: independent layout, HOW/week, flags and chained parity passed\n');
report=struct('subframes',[1 2 3],'prior_states',4, ...
    'scope','SF1-3 layout only; no SF4/5, serialization or continuous scene');
end

function reject(f)
failed=false;try,f();catch ex,failed=startsWith(ex.identifier,'gnss:');end
assert(failed,'Invalid ephemeris subframe request accepted');
end
