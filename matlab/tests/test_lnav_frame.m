function report=test_lnav_frame()
assert(~isempty(which('gnss.gps_lnav_page')),'LNAV page interface missing');
[e,t,options,p4,p5]=lnav_test_fixture();
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
ref=jsondecode(fileread(fullfile(root,'build/reference/gps-reference.json')));
assert(isfield(ref,'page_subframes'),'Independent SF4/5 reference missing');
for page=1:25
    [words,next,data,back]=gnss.gps_lnav_frame(e,t,options,3,p4{page},p5{page});
    assert(isequal(size(words),[5 10]) && next==0 && back.toe==e.toe);
    state=3;
    for sf=1:5
        for w=1:10
            [payload,state]=gnss.gps_lnav_decode(words(sf,w),state);
            assert(payload==data(sf,w));
            if w==2 || w==10,assert(state==0);end
        end
        assert(bitshift(data(sf,2),-7)==uint32(86400+sf));
        assert(bitand(bitshift(data(sf,2),-2),uint32(7))==sf);
    end
    for sf=4:5
        r=ref.page_subframes((sf-4)*25+page);
        assert(isequal(double(words(sf,:)),reshape(r.words,1,10)), ...
            'SF4/5 differs from independent C word chain');
    end
end
% Dummy almanacs have 182 alternating source bits, excluding header/tail.
for sf=4:5
    page=2;if sf==5,page=1;end
    p=gnss.gps_lnav_dummy(sf,page);
    assert(bitand(bitshift(p.payload(1),-16),uint32(63))==0);
    raw=zeros(1,192,'uint8');
    for k=1:8,raw((k-1)*24+(1:24))=uint8(bitget(p.payload(k),24:-1:1));end
    assert(isequal(raw(9:190),uint8(mod(1:182,2))));
    bad=p.payload;bad(2)=bitxor(bad(2),uint32(1));
    reject(@() gnss.gps_lnav_page(sf,page,bad));
end
reject(@() gnss.gps_lnav_dummy(4,18));
reject(@() gnss.gps_lnav_dummy(5,25));
reject(@() gnss.gps_lnav_page(3,1,zeros(1,8)));
reject(@() gnss.gps_lnav_page(4,26,p4{1}.payload));
bad=p4{1}.payload;bad(1)=bitxor(bad(1),uint32(2^22));
reject(@() gnss.gps_lnav_page(4,1,bad));
bad=p4{1}.payload;bad(1)=uint32(2^22+56*2^16);
reject(@() gnss.gps_lnav_page(4,1,bad));
bad=p4{1}.payload;bad(8)=bitor(bad(8),uint32(1));
reject(@() gnss.gps_lnav_page(4,1,bad));
bad=double(p4{1}.payload);bad(3)=2^24;reject(@() gnss.gps_lnav_page(4,1,bad));
bad(3)=NaN;reject(@() gnss.gps_lnav_page(4,1,bad));
reject(@() gnss.gps_lnav_frame(e,t,options,0,p4{1},p5{2}));
bad=p4{1};bad.payload(1)=0;
reject(@() gnss.gps_lnav_frame(e,t,options,0,bad,p5{1}));
e.toe=t.tow-7184;e.toc=e.toe;
reject(@() gnss.gps_lnav_frame(e,t,options,0,p4{1},p5{1}));
% Serialization is subframe-major, then word-major, then MSB-first.
w=zeros(2,10,'uint32');w(1,1)=2^29;w(1,2)=1;w(2,1)=2^28;
b=gnss.gps_lnav_serialize(w);
assert(isequal(find(b),[1 60 302]) && numel(b)==600);
reject(@() gnss.gps_lnav_serialize(ones(3,9)));
reject(@() gnss.gps_lnav_serialize(2^30*ones(1,10)));
report=struct('pages_per_subframe',25,'independent_subframes',50, ...
    'scope','Synthetic page bodies; framing checks do not validate almanac/UTC semantics');
fprintf('LNAV frames: 50 independent SF4/5 chains, page IDs, dummy data and MSB order passed\n');
end

function reject(f)
bad=false;try,f();catch ex,bad=startsWith(ex.identifier,'gnss:');end
assert(bad,'Invalid LNAV page/frame input accepted');
end
