function report=test_lnav_stream()
assert(~isempty(which('gnss.gps_lnav_stream')),'LNAV stream interface missing');
[e,t,options,p4,p5]=lnav_test_fixture();
s=gnss.gps_lnav_stream(e,t,options,2,p4,p5,24,26);
assert(numel(s.bits)==39000 && all(s.bits==0 | s.bits==1));
assert(isequal(s.pages,[24 25 1:23 24]));
a=gnss.gps_lnav_stream(e,t,options,2,p4,p5,24,12);
b=gnss.gps_lnav_stream(e,gnss.gps_time(t.week,t.tow+360),options,0,p4,p5,11,14);
assert(isequal(s.bits,[a.bits b.bits]),'Chunking changed page or parity state');
assert(isequal(s.signs,int8(1-2*double(s.bits))));
for offset=[0 .001 .0199999 .02 29.9999999 30 779.9999999]
    q=gnss.gps_lnav_lookup(s,gnss.gps_time(t.week,t.tow+offset));
    assert(q.bit_index==floor(offset*50));
    assert(q.sign==s.signs(q.bit_index+1));
    assert(q.code_epoch==floor(offset*1000));
    assert(q.code_phase_chips>=0 && q.code_phase_chips<1023);
end
q=gnss.gps_lnav_lookup(s,gnss.gps_time(t.week,t.tow+.0205));
assert(abs(q.code_phase_chips-511.5)<.001);
reject(@() gnss.gps_lnav_lookup(s,gnss.gps_time(t.week,t.tow-1e-6)));
reject(@() gnss.gps_lnav_lookup(s,gnss.gps_time(t.week,t.tow-eps(t.tow))));
reject(@() gnss.gps_lnav_lookup(s,s.end_time));
q=gnss.gps_lnav_lookup(s,gnss.gps_time(s.end_time.week,s.end_time.tow-eps(s.end_time.tow)));
assert(q.bit_index==38999,'Last representable in-range time was discarded');
reject(@() gnss.gps_lnav_lookup(s,gnss.gps_time(t.week+1,t.tow)));
% Explicit page phase continues over a week; HOW wraps but page does not reset.
e.toe=604768;e.toc=e.toe;
w=gnss.gps_lnav_stream(e,gnss.gps_time(2190,604770),options,0,p4,p5,24,3);
assert(isequal(w.pages,[24 25 1]));
q=gnss.gps_lnav_lookup(w,gnss.gps_time(2191,0));
assert(q.bit_index==1500 && q.code_epoch==30000);
q=gnss.gps_lnav_lookup(w,gnss.gps_time(2191,60-eps(60)));
assert(q.bit_index==4499 && q.code_epoch==89999);
reject(@() gnss.gps_lnav_lookup(w,w.end_time));
% Inspect transmitted week and SF5 HOW on the two sides of the week.
for frame=1:2
    state=0;data=zeros(5,10,'uint32');
    for sf=1:5
        for word=1:10
            [data(sf,word),state]=gnss.gps_lnav_decode(w.words((frame-1)*5+sf,word),state);
        end
    end
    assert(bitshift(data(1,3),-14)==141+frame);
    assert(bitshift(data(5,2),-7)==5*(frame-1));
end
% Query uses already clock-corrected signal time directly.
e.toe=518400;e.toc=e.toe;
[~,back]=gnss.gps_quantize(e);
r=gnss.range_model(back,gnss.gps_time(t.week,t.tow+1),[6378137;0;0],[0;0;0]);
q=gnss.gps_lnav_lookup(s,r.signal_time);
offset=r.signal_time.tow-t.tow;
assert(q.bit_index==floor(offset*50));
reject(@() gnss.gps_lnav_stream(e,t,options,0,p4,p5,0,1));
reject(@() gnss.gps_lnav_stream(e,t,options,0,p4,p5,1,241));
bad=p4;bad{4}=[];reject(@() gnss.gps_lnav_stream(e,t,options,0,bad,p5,1,1));
report=struct('frames',26,'page_wrap_verified',true,'week_wrap_verified',true, ...
    'chunk_continuity_verified',true,'time_source','range_model.signal_time');
fprintf('LNAV stream: 26 frames, page/week wrap, chunk continuity and signal-time lookup passed\n');
end

function reject(f)
bad=false;try,f();catch ex,bad=startsWith(ex.identifier,'gnss:');end
assert(bad,'Invalid LNAV stream/time input accepted');
end
