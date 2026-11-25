function [e,t,options,pages4,pages5]=lnav_test_fixture()
% Synthetic page bodies for framing tests only, not usable almanac/UTC data.
root=fileparts(fileparts(fileparts(mfilename('fullpath'))));
records=gnss.read_rinex_nav(fullfile(root,'reference/gps-sdr-sim/brdc0010.22n'));
e=records(1);e.week=2190;e.toc_week=2190;e.toe=518400;e.toc=518400;
t=gnss.gps_time(2190,518400);
options=struct('fit_flag',0,'aodo',0,'alert',0,'anti_spoof',0,'integrity',0);
ids4=[57 25 26 27 28 57 29 30 31 32 57 62 52 53 54 57 55 56 58 59 57 60 61 62 63];
pages4=cell(1,25);pages5=cell(1,25);
for sf=4:5
    ids=ids4;if sf==5,ids=[1:24 51];end
    for page=1:25
        payload=uint32(sf*2^20+page*2^12+(1:8)*16);
        payload(1)=uint32(2^22+ids(page)*2^16+page*256+sf);
        p=gnss.gps_lnav_page(sf,page,payload);
        if sf==4,pages4{page}=p;else,pages5{page}=p;end
    end
end
end
