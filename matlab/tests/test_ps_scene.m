function report=test_ps_scene()
% Independent floating model checks C selection, epochs and sample events.
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
x=jsondecode(fileread(fullfile(root,'build/reference/ps-scene.json')));
[records,h]=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));
v=struct('start_time',gnss.gps_time(2190,500000),'end_time',gnss.gps_time(2191,100000));
[p4,p5]=gnss.gps_lnav_almanac_pages(struct([]),gnss.gps_time(2190,516096),63*ones(1,32),zeros(1,32),zeros(1,32),v);
p4{18}=gnss.gps_lnav_iono_utc(h,struct('week',2191,'dn',1,'delta_tlsf',18),v);
[p4,p5]=gnss.gps_lnav_complete_simulation(p4,p5,v,'GPS SIM TEST');
o=struct('fit_flag',0,'aodo',31,'alert',0,'anti_spoof',0,'integrity',0);
max_range=0;max_rate=0;max_code=0;max_carrier=0;epochs=0;events=0;
for ci=1:numel(x.cases)
    c=x.cases(ci);e=records;
    if ci==3,for k=1:numel(e),e(k).toe=604768;e(k).toc=604768;end,end
    % Choose each PRN's closest healthy, quantized, fully covered record.
    best=cell(1,32);ages=inf(1,32);els=-inf(1,32);
    for k=1:numel(e)
        if e(k).health~=0,continue;end
        try
            [~,q]=gnss.gps_quantize(e(k));
            if q.iode>=240,continue;end
            t1=c.start;t2=gnss.gps_time(t1.week,t1.tow+c.duration_ms/1000);
            a=gnss.range_model(q,t1,c.receiver_m,c.velocity_mps);
            b=gnss.range_model(q,t2,c.receiver_m+c.velocity_mps*c.duration_ms/1000,c.velocity_mps);
            ns=gnss.gps_time(a.signal_time.week,floor(a.signal_time.tow/30)*30);
            nf=floor(delta(b.signal_time,ns)/30)+1;ne=gnss.gps_time(ns.week,ns.tow+30*nf);
            if nf<1 || nf>240 || max(abs([delta(ns,struct('week',q.week,'tow',q.toe)), ...
                    delta(ne,struct('week',q.week,'tow',q.toe)), ...
                    delta(ns,struct('week',q.toc_week,'tow',q.toc)), ...
                    delta(ne,struct('week',q.toc_week,'tow',q.toc))]))>7200,continue;end
            age=abs(delta(t1,struct('week',q.week,'tow',q.toe)));
            if age<ages(q.svid)
                ages(q.svid)=age;best{q.svid}=q;els(q.svid)=elevation(c.receiver_m,a.satellite_rx_frame_m);
            end
        catch ex
            if ~startsWith(ex.identifier,'gnss:'),rethrow(ex);end
        end
    end
    eligible=find(els>=5*pi/180);ordered=sortrows([-els(eligible)' eligible'],[1 2]);
    expected=ordered(1:min(8,size(ordered,1)),2)';
    actual=arrayfun(@(ch) ch.ephemeris.svid,c.channels)';
    assert(isequal(expected,reshape(actual,1,[])),'PS channel selection mismatch');
    streams=cell(1,numel(c.channels));
    for j=1:numel(c.channels)
        ch=c.channels(j);q=best{ch.ephemeris.svid};fields=fieldnames(ch.ephemeris);
        for f=1:numel(fields),name=fields{f};assert(q.(name)==ch.ephemeris.(name));end
        assert(abs(els(q.svid)-ch.elevation)<1e-12);
        nf=round(delta(ch.navigation_end,ch.navigation_start)/30);
        page=mod(round(delta(ch.navigation_start,c.navigation_epoch)/30),25)+1;
        assert(page==ch.first_page);
        streams{j}=gnss.gps_lnav_stream(q,ch.navigation_start,o,0,p4,p5,page,nf);
    end
    for k=1:numel(c.epochs)
        ep=c.epochs(k);assert(abs(delta(ep.receive_time,c.start)-ep.sample/c.sample_rate_hz)<1e-9);
        for j=1:numel(c.channels)
            [r,p,carrier]=at(c,j,ep.sample,streams{j});z=ep.channels(j);
            max_range=max(max_range,abs(r.pseudorange_m-z.pseudorange_m));
            max_rate=max(max_rate,abs(r.pseudorange_rate_mps-z.rate_mps));
            max_code=max(max_code,abs(p.code_phase_chips-z.code_phase));
            d=abs(carrier-z.carrier_phase);max_carrier=max(max_carrier,min(d,1-d));
            assert(abs(r.doppler_hz-z.doppler_hz)<1e-4 && abs(r.code_hz-z.code_hz)<1e-6);
            assert(abs(delta(r.signal_time,z.signal_time))<1e-9);
            assert(p.bit_index==z.bit_index && p.code_epoch==z.code_epoch && p.sign==z.sign);
            epochs=epochs+1;
        end
    end
    for k=1:numel(c.event_blocks)
        block=c.event_blocks(k);j=block.channel;ev=block.events;
        assert(ev(1,1)==block.first);
        for n=1:size(ev,1)
            [~,p]=at(c,j,ev(n,1),streams{j});
            assert(p.bit_index==ev(n,2) && p.sign==ev(n,3));
            if n>1
                [~,before]=at(c,j,ev(n,1)-1,streams{j});
                assert(before.bit_index+1==p.bit_index && ev(n,2)==ev(n-1,2)+1);
            end
            events=events+1;
        end
    end
end
assert(max_range<1e-6 && max_rate<1e-5 && max_code<.001 && max_carrier<1e-5);
report=struct('scenarios',numel(x.cases),'channel_epochs',epochs,'symbol_events',events, ...
    'max_pseudorange_m',max_range,'max_rate_mps',max_rate,'max_code_phase_chips',max_code, ...
    'max_carrier_phase_cycles',max_carrier,'selection_verified',true,'first_sample_boundary_verified',true);
fprintf('PS scene: %d scenarios, %d channel epochs, %d exact symbol events match MATLAB\n',numel(x.cases),epochs,events);
end
function d=delta(a,b)
d=(a.week-b.week)*604800+(a.tow-b.tow);
end
function [r,p,carrier]=at(c,j,sample,stream)
dt=sample/c.sample_rate_hz;t=gnss.gps_time(c.start.week,c.start.tow+dt);
r=gnss.range_model(c.channels(j).ephemeris,t,c.receiver_m+c.velocity_mps*dt,c.velocity_mps);
p=gnss.gps_lnav_lookup(stream,r.signal_time);
carrier=mod(-r.pseudorange_m*1575.42e6/299792458,1);
end
function el=elevation(rx,sat)
rx=rx(:);sat=sat(:);ecc2=6.6943799901413165e-3;
radius=hypot(rx(1),rx(2));lat=atan2(rx(3),radius*(1-ecc2));lon=atan2(rx(2),rx(1));
for k=1:12,n=6378137/sqrt(1-ecc2*sin(lat)^2);lat=atan2(rx(3)+ecc2*n*sin(lat),radius);end
up=[cos(lat)*cos(lon);cos(lat)*sin(lon);sin(lat)];d=sat-rx;
el=asin(max(-1,min(1,dot(up,d)/norm(d))));
end
