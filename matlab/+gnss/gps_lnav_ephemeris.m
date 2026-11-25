function [words,next,data,back] = gps_lnav_ephemeris(e,t,options,previous)
%GPS_LNAV_EPHEMERIS Encode only contiguous LNAV subframes 1,2,3 (18 s).
% t is the leading edge of subframe 1, GPST tow divisible by 30 seconds.
% Explicit status/fit/AODO flags are required; no pages 4/5 are fabricated.
% words/data are 3x10 uint32, each word MSB-first. previous packs D29*/D30*.
previous=lnav_uint(previous,2,'previous');
if ~isstruct(options) || ~isscalar(options),error('gnss:LnavArgument','Expected options');end
names={'fit_flag','aodo','alert','anti_spoof','integrity'};widths=[1 5 1 1 1];
for k=1:numel(names)
    if ~isfield(options,names{k}),error('gnss:LnavArgument','Missing option: %s',names{k});end
    options.(names{k})=double(lnav_uint(options.(names{k}),widths(k),names{k}));
end
t=gnss.gps_time(t.week,t.tow);
if t.week<0 || mod(t.tow,30)~=0
    error('gnss:LnavTime','Expected a nonnegative GPST subframe-1 boundary');
end
[q,back]=gnss.gps_quantize(e);
% Table 20-XII: all allowed IODCs whose low byte is 240..255 describe
% extended fits. The remaining IODCs permit either four- or six-hour fits.
if q.iode>=240 && options.fit_flag~=1
    error('gnss:LnavFit','This IODC requires an extended fit interval');
end
% Validate full-week age over the emitted interval, including clock epoch.
gnss.sat_state(back,t);gnss.sat_state(back,gnss.gps_time(t.week,t.tow+18));
data=zeros(3,10,'uint32');
for sf=1:3
    data(sf,1)=pack([139 0 options.integrity 0],[8 14 1 1]);
    next_tow=mod(t.tow+6*sf,604800)/6;
    data(sf,2)=pack([next_tow options.alert options.anti_spoof sf 0],[17 1 1 3 2]);
end
data(1,3)=pack([mod(t.week,1024) q.code_l2 q.ura_index q.health floor(q.iodc/256)],[10 2 4 6 2]);
data(1,4)=pack([q.l2_pflag 0],[1 23]);
data(1,7)=pack([0 q.tgd],[16 8]);
data(1,8)=pack([mod(q.iodc,256) q.toc],[8 16]);
data(1,9)=pack([q.af2 q.af1],[8 16]);
data(1,10)=pack([q.af0 0],[22 2]);
data(2,3)=pack([q.iode q.crs],[8 16]);
data(2,4)=pack([q.deltan high(q.m0)],[16 8]);
data(2,5)=pack(low(q.m0),24);
data(2,6)=pack([q.cuc high(q.ecc)],[16 8]);
data(2,7)=pack(low(q.ecc),24);
data(2,8)=pack([q.cus high(q.sqrta)],[16 8]);
data(2,9)=pack(low(q.sqrta),24);
data(2,10)=pack([q.toe options.fit_flag options.aodo 0],[16 1 5 2]);
data(3,3)=pack([q.cic high(q.omg0)],[16 8]);
data(3,4)=pack(low(q.omg0),24);
data(3,5)=pack([q.cis high(q.inc0)],[16 8]);
data(3,6)=pack(low(q.inc0),24);
data(3,7)=pack([q.crc high(q.aop)],[16 8]);
data(3,8)=pack(low(q.aop),24);
data(3,9)=pack(q.omgdot,24);
data(3,10)=pack([q.iode q.idot 0],[8 14 2]);
words=zeros(3,10,'uint32');state=previous;
for sf=1:3
    for w=1:10
        [words(sf,w),state,data(sf,w)]=gnss.gps_lnav_word(data(sf,w),state,w==2 || w==10);
    end
end
next=state;
end

function word=pack(values,widths)
% Input values were range-checked before this explicit two's complement pack.
assert(sum(widths)==24 && numel(values)==numel(widths));word=uint32(0);
for k=1:numel(values)
    word=bitor(bitshift(word,widths(k)),uint32(mod(values(k),2^widths(k))));
end
end

function value=high(integer)
value=floor(mod(integer,2^32)/2^24);
end

function value=low(integer)
value=mod(integer,2^24);
end
