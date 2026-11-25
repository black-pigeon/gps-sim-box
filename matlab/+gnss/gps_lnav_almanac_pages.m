function [pages4,pages5]=gps_lnav_almanac_pages(almanacs,epoch,health,config,as_flags,validity)
%GPS_LNAV_ALMANAC_PAGES Consistent almanac banks; other SF4 pages stay empty.
% Missing SVs require health63. Every supplied SV shares full week/toa and
% eight-bit health must summarize to its six-bit page25 health value.
[page4,page5]=gnss.gps_lnav_health(epoch,health,config,as_flags,validity);
validity=page4.validity;health=reshape(double(health),1,32);
if ~isstruct(almanacs),error('gnss:LnavSemantic','Explicit almanac struct array required');end
seen=false(1,32);pages4=cell(1,25);pages5=cell(1,25);
for k=1:numel(almanacs)
    a=almanacs(k);p=gnss.gps_lnav_almanac(a,validity);sv=a.svid;
    if seen(sv) || a.week~=epoch.week || a.toa~=epoch.tow
        error('gnss:LnavSemantic','Duplicate SV or inconsistent almanac reference epoch');
    end
    summary=double(a.health>=32)*32+mod(a.health,32);
    if summary~=health(sv) || health(sv)==63
        error('gnss:LnavSemantic','Inconsistent8/6bit health or unavailable SV');
    end
    seen(sv)=true;
    if p.subframe==4,pages4{p.page}=p;else,pages5{p.page}=p;end
end
for sv=find(~seen)
    if health(sv)~=63,error('gnss:LnavSemantic','Missing SV must have unavailable health63');end
    if sv<=24
        p=gnss.gps_lnav_dummy(5,sv);p.validity=validity;pages5{sv}=p;
    else
        number=[2:5 7:10];number=number(sv-24);
        p=gnss.gps_lnav_dummy(4,number);p.validity=validity;pages4{number}=p;
    end
end
pages4{25}=page4;pages5{25}=page5;
end
