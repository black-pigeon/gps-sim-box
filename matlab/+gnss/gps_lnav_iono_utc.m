function [page,back]=gps_lnav_iono_utc(header,leap,validity)
%GPS_LNAV_IONO_UTC Explicit SF4 page18, IS-GPS-200N Tables20-IX/X.
% Fields follow read_rinex_nav's header. leap supplies full week, dn and
% delta_tlsf, even for no change. Coefficients use semicircle model units.
if ~isstruct(header) || ~isscalar(header) ...
        || ~all(isfield(header,{'ion_alpha','ion_beta','utc','leap_seconds'}))
    error('gnss:LnavSemantic','Complete ionosphere/UTC input required');
end
back=header;ion=zeros(1,8,'uint32');scales=[2^-30 2^-27 2^-24 2^-24 2^11 2^14 2^16 2^16];
for group=1:2
    keys={'ion_alpha','ion_beta'};key=keys{group};values=header.(key);
    if ~isnumeric(values) || ~isreal(values) || ~isvector(values) || numel(values)~=4
        error('gnss:LnavSemantic','Four real %s coefficients required',key);
    end
    back.(key)=reshape(values,1,4);
    for k=1:4
        idx=(group-1)*4+k;
        [ion(idx),back.(key)(k)]=lnav_quantized(struct('x',values(k)),'x',8,true,scales(idx));
    end
end
utc=header.utc;
[a0,back.utc.a0]=lnav_quantized(utc,'a0',32,true,2^-30);
[a1,back.utc.a1]=lnav_quantized(utc,'a1',24,true,2^-50);
tot=lnav_number(utc,'tot',0,602112,true);
if mod(tot,4096)~=0,error('gnss:LnavSemantic','UTC tot must be a multiple of4096');end
week=lnav_number(utc,'week',0,1e6,true);
lsweek=lnav_number(leap,'week',0,1e6,true);
dn=lnav_number(leap,'dn',1,7,true);
tls=lnav_number(header,'leap_seconds',-128,127,true);
tlsf=lnav_number(leap,'delta_tlsf',-128,127,true);
validity=lnav_interval(validity,[week lsweek]);
u=zeros(1,8,'uint32');
u(1)=uint32(2^22+56*2^16)+bitshift(ion(1),8)+ion(2);
u(2)=bitshift(ion(3),16)+bitshift(ion(4),8)+ion(5);
u(3)=bitshift(ion(6),16)+bitshift(ion(7),8)+ion(8);
u(4)=a1;u(5)=bitshift(a0,-8);
u(6)=bitshift(bitand(a0,uint32(255)),16)+uint32(tot/4096*256+mod(week,256));
u(7)=uint32(mod(tls,256)*2^16+mod(lsweek,256)*256+dn);
u(8)=uint32(mod(tlsf,256)*2^16);
page=gnss.gps_lnav_page(4,18,u);page.validity=validity;page.semantic='iono_utc';
end
