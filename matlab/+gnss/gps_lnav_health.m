function [page4,page5]=gps_lnav_health(epoch,health,config,as_flags,validity)
%GPS_LNAV_HEALTH Explicit32SV six-bit health, configuration0..5 and A-S0/1.
% Health63 is unavailable; configuration0 means no information. Reserved
% configuration6/7 rejected. No conversion from eight-bit health by masking.
week=lnav_number(epoch,'week',0,1e6,true);toa=lnav_number(epoch,'tow',0,602112,true);
if mod(toa,4096)~=0,error('gnss:LnavSemantic','Health toa must be a multiple of4096');end
health=vector(health,63);config=vector(config,5);as_flags=vector(as_flags,1);
validity=lnav_interval(validity,week);
% Use a packed source-bit stream so PRN25 and the reserved2bits in word8
% cannot be confused with four uniform health slots in that word.
bits=[field(1,2) field(63,6)];
for k=1:32,bits=[bits field(as_flags(k)*8+config(k),4)];end %#ok<AGROW>
bits=[bits 0 0];
for k=25:32,bits=[bits field(health(k),6)];end %#ok<AGROW>
bits=[bits zeros(1,6)];
page4=gnss.gps_lnav_page(4,25,words(bits));
bits=[field(1,2) field(51,6) field(toa/4096,8) field(mod(week,256),8)];
for k=1:24,bits=[bits field(health(k),6)];end %#ok<AGROW>
page5=gnss.gps_lnav_page(5,25,words([bits zeros(1,24)]));
page4.validity=validity;page5.validity=validity;
page4.semantic='health_config';page5.semantic='health_epoch';
end
function x=vector(x,hi)
if ~(isnumeric(x) || islogical(x)) || ~isreal(x) || ~isvector(x) || numel(x)~=32 ...
        || any(~isfinite(x)) || any(x~=fix(x)) || any(x<0) || any(x>hi)
    error('gnss:LnavSemantic','Expected32 bounded integer values');
end
x=reshape(double(x),1,32);
end
function b=field(x,n)
b=double(bitget(uint32(x),n:-1:1));
end
function u=words(bits)
u=zeros(1,8,'uint32');
for k=1:8,u(k)=uint32(bits((k-1)*24+(1:24))*2.^(23:-1:0)');end
end
