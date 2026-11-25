function [page,back]=gps_lnav_almanac(a,validity)
%GPS_LNAV_ALMANAC One explicit SV almanac, IS-GPS-200N Table20-VI.
% Angles enter in radians. delta_i is relative to0.30*pi; no ephemeris fit.
% Layout also cross-checked with pinned MIT multi-sdr-gps-sim/navmsg.c.
svid=lnav_number(a,'svid',1,32,true);week=lnav_number(a,'week',0,1e6,true);
toa=lnav_number(a,'toa',0,602112,true);
if mod(toa,4096)~=0,error('gnss:LnavSemantic','Almanac toa must be a multiple of4096');end
health=lnav_number(a,'health',0,255,true);
layout={'ecc',16,false,2^-21;'delta_i',16,true,pi*2^-19; ...
    'omgdot',16,true,pi*2^-38;'sqrta',24,false,2^-11; ...
    'omg0',24,true,pi*2^-23;'aop',24,true,pi*2^-23;'m0',24,true,pi*2^-23; ...
    'af0',11,true,2^-20;'af1',11,true,2^-38};
q=struct();back=a;
for k=1:size(layout,1)
    key=layout{k,1};
    [q.(key),back.(key)]=lnav_quantized(a,key,layout{k,2},layout{k,3},layout{k,4});
end
if a.ecc<0 || a.ecc>.03 || back.ecc>.03 || a.sqrta<2530 || a.sqrta>=8192 ...
        || a.omgdot/pi < -1.19e-7 || a.omgdot>0
    error('gnss:LnavSemantic','Almanac outside Table20-VI physical range');
end
validity=lnav_interval(validity,week);
u=zeros(1,8,'uint32');u(1)=uint32(2^22+svid*2^16)+q.ecc;
u(2)=uint32(toa/4096*2^16)+q.delta_i;
u(3)=bitshift(q.omgdot,8)+uint32(health);
u(4)=q.sqrta;u(5)=q.omg0;u(6)=q.aop;u(7)=q.m0;
u(8)=bitshift(q.af0,-3)*uint32(2^16)+bitshift(q.af1,5)+bitshift(bitand(q.af0,uint32(7)),2);
sf=5;number=svid;
if svid>24
    sf=4;numbers=[2:5 7:10];number=numbers(svid-24);
end
page=gnss.gps_lnav_page(sf,number,u);page.validity=validity;page.semantic='almanac';
end
