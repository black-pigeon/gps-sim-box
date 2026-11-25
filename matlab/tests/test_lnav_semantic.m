function report=test_lnav_semantic()
assert(~isempty(which('gnss.gps_lnav_iono_utc')),'Semantic LNAV encoder missing');
[h,leap,a,v]=semantic_test_fixture();
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
ref=jsondecode(fileread(fullfile(root,'build/reference/multi-nav-reference.json')));
[p,b]=gnss.gps_lnav_iono_utc(h,leap,v);
assert(p.subframe==4 && p.page==18 && isequal(p.validity,v));
assert(isequal(double(p.payload),reshape(ref.iono_utc,1,8)));
assert(isequaln(b,h));
% Literal signed A0/A1 split, WNt modulo256, future week and DN.
assert(isequal(p.payload,uint32(hex2dec({'780DFF','FF0239','F1FF11', ...
    '8B344F','F8A432','EB248F','129803','130000'}))'));
bad=h;bad.ion_alpha=[];reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.utc=[];reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.leap_seconds=[];reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.ion_beta(2)=1+2i;reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.ion_alpha(1)=128*2^-30;reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.utc.tot=147457;reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=h;bad.utc.tot=606208;reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=leap;bad.dn=0;reject(@() gnss.gps_lnav_iono_utc(h,bad,v));
bad=leap;bad.delta_tlsf=18.5;reject(@() gnss.gps_lnav_iono_utc(h,bad,v));
bad=h;bad.utc.week=2191+256;reject(@() gnss.gps_lnav_iono_utc(bad,leap,v));
bad=leap;bad.week=2191+128;reject(@() gnss.gps_lnav_iono_utc(h,bad,v));
% Tie rounding is away from zero; coefficients are not radians.
bad=h;bad.ion_alpha(1:2)=[.5*2^-30 -.5*2^-27];
[~,back]=gnss.gps_lnav_iono_utc(bad,leap,v);
assert(isequal(back.ion_alpha(1:2),[2^-30 -2^-27]));
[p,b]=gnss.gps_lnav_almanac(a,v);
assert(p.subframe==4 && p.page==2 && isequaln(a,b));
assert(isequal(p.payload,uint32(hex2dec({'593039','24F6D7','B1E0A5', ...
    'A110A3','ED2979','74CBB1','CB40EB','DF3FFC'}))'));
% Reuse all 32 upstream C almanac encodings; convert radians explicitly.
for k=0:31
    x=a;x.svid=k+1;x.health=k;x.ecc=(12345+k)*2^-21;
    x.delta_i=(-2345+k)*pi*2^-19;x.omgdot=(-20000+k)*pi*2^-38;
    x.sqrta=(10555555+k)*2^-11;x.omg0=(-1234567+k)*pi*2^-23;
    x.aop=(7654321-k)*pi*2^-23;x.m0=(-3456789+k)*pi*2^-23;
    x.af0=(-257+k)*2^-20;x.af1=(511-k)*2^-38;
    q=gnss.gps_lnav_almanac(x,v);
    assert(isequal(double(q.payload),reshape(ref.almanacs(k+1,:),1,8)));
end
for pair={'svid',33;'week',2191+256;'toa',147457;'ecc',.031; ...
        'sqrta',8192;'omgdot',1e-10;'delta_i',pi;'af0',1024*2^-20; ...
        'health',256;'m0',NaN;'af1',1+1i}'
    x=a;x.(pair{1})=pair{2};reject(@() gnss.gps_lnav_almanac(x,v));
end
epoch=gnss.gps_time(2191,147456);health=0:31;
[p4,p5]=gnss.gps_lnav_health(epoch,health,ones(1,32),zeros(1,32),v);
assert(isequal(double(p4.payload),reshape(ref.health4,1,8)));
assert(isequal(double(p5.payload),reshape(ref.health5,1,8)));
[p4,p5]=gnss.gps_lnav_health(epoch,health,mod(0:31,6),mod(0:31,2),v);
assert(isequal(p4.payload,uint32(hex2dec({'7F092B','4D092B','4D092B','4D092B', ...
    '4D092B','4D0918','65A6DC','75E7C0'}))'));
assert(isequal(p5.payload,uint32(hex2dec({'73248F','001083','105187','20928B', ...
    '30D38F','411493','515597','000000'}))'));
reject(@() gnss.gps_lnav_health(epoch,zeros(1,31),ones(1,32),zeros(1,32),v));
reject(@() gnss.gps_lnav_health(epoch,64*ones(1,32),ones(1,32),zeros(1,32),v));
reject(@() gnss.gps_lnav_health(epoch,health,6*ones(1,32),zeros(1,32),v));
reject(@() gnss.gps_lnav_health(epoch,health,ones(1,32),2*ones(1,32),v));
% Page-bank assembly enforces common epoch and unavailable SV policy.
health=63*ones(1,32);health(25)=37; % 8-bit165 => data bad + signal code5.
[bank4,bank5]=gnss.gps_lnav_almanac_pages(a,epoch,health,zeros(1,32),zeros(1,32),v);
assert(isempty(bank4{1}) && isempty(bank4{18}) && bank4{2}.sv_id==25);
assert(bank5{1}.sv_id==0 && bank4{25}.page==25 && bank5{25}.page==25);
reject(@() gnss.gps_lnav_almanac_pages([a a],epoch,health,zeros(1,32),zeros(1,32),v));
x=a;x.toa=x.toa+4096;
reject(@() gnss.gps_lnav_almanac_pages(x,epoch,health,zeros(1,32),zeros(1,32),v));
bad=health;bad(25)=5;
reject(@() gnss.gps_lnav_almanac_pages(a,epoch,bad,zeros(1,32),zeros(1,32),v));
bad=health;bad(1)=0;
reject(@() gnss.gps_lnav_almanac_pages(a,epoch,bad,zeros(1,32),zeros(1,32),v));
[e,t,options,raw4,raw5]=lnav_test_fixture();
valid=struct('start_time',gnss.gps_time(t.week,t.tow+18), ...
    'end_time',gnss.gps_time(t.week,t.tow+24));
page=gnss.gps_lnav_iono_utc(h,leap,valid);
[words,~,source]=gnss.gps_lnav_frame(e,t,options,0,page,raw5{18});
state=0;
for sf=1:5
    for w=1:10
        [payload,state]=gnss.gps_lnav_decode(words(sf,w),state);
        assert(payload==source(sf,w));
    end
end
% Stream revalidation must retain validity instead of erasing page metadata.
raw4{18}=page;
gnss.gps_lnav_stream(e,t,options,0,raw4,raw5,18,1);
reject(@() gnss.gps_lnav_stream(e,t,options,0,raw4,raw5,18,26));
badpage=rmfield(page,'validity');
reject(@() gnss.gps_lnav_frame(e,t,options,0,badpage,raw5{18}));
valid.end_time.tow=valid.end_time.tow-.001;
page=gnss.gps_lnav_iono_utc(h,leap,valid);
reject(@() gnss.gps_lnav_frame(e,t,options,0,page,raw5{18}));
valid.end_time.tow=t.tow+30;valid.start_time.tow=t.tow+18.001;
page=gnss.gps_lnav_iono_utc(h,leap,valid);
reject(@() gnss.gps_lnav_frame(e,t,options,0,page,raw5{18}));
bad=v;bad.end_time=bad.start_time;
reject(@() gnss.gps_lnav_almanac(a,bad));
bad=v;bad.end_time.week=2191+128;
reject(@() gnss.gps_lnav_almanac(a,bad));
report=struct('independent_almanacs',32,'independent_other_pages',3, ...
    'literal_page_layouts',4,'source',ref.provenance, ...
    'scope','Explicit semantic inputs; no automatic almanac generation, scene or RF');
fprintf('Semantic LNAV: 35 upstream C pages, literal layouts and validity/consistency passed\n');
end
function reject(f)
bad=false;try,f();catch ex,bad=startsWith(ex.identifier,'gnss:');end
assert(bad,'Invalid semantic LNAV input was accepted');
end
