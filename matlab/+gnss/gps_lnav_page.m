function page=gps_lnav_page(sf,number,payload)
%GPS_LNAV_PAGE Validate SF4/5 framing and explicit word-3..10 source data.
% This checks headers/widths, not semantic validity of almanac/UTC/NMCT data.
sf=double(lnav_uint(sf,3,'subframe'));number=double(lnav_uint(number,5,'page'));
if ~ismember(sf,[4 5]) || number<1 || number>25
    error('gnss:LnavPage','Expected subframe 4/5 and page 1..25');
end
if ~isnumeric(payload) || ~isreal(payload) || ~isvector(payload) || numel(payload)~=8 ...
        || any(~isfinite(payload)) || any(payload~=fix(payload)) ...
        || any(payload<0) || any(double(payload)>2^24-1)
    error('gnss:LnavPage','Expected eight unsigned 24-bit source words');
end
payload=reshape(uint32(payload),1,8);
ids=[57 25 26 27 28 57 29 30 31 32 57 62 52 53 54 57 55 56 58 59 57 60 61 62 63];
if sf==5,ids=[1:24 51];end
expected=ids(number);actual=double(bitand(bitshift(payload(1),-16),uint32(63)));
if bitshift(payload(1),-22)~=1
    error('gnss:LnavPage','Only Data ID 2 (binary 01) is supported');
end
if actual~=expected && ~(actual==0 && expected<=32)
    error('gnss:LnavPage','SV ID does not match the assigned page');
end
if bitand(payload(8),uint32(3))~=0
    error('gnss:LnavPage','Leave word-10 non-information bits zero for the encoder');
end
if actual==0
    % 182 dummy source bits alternate, excluding the 8-bit header and tail.
    pattern=uint32(hex2dec('AAAAAA'));
    if bitget(payload(1),16)==0,pattern=bitxor(pattern,uint32(2^24-1));end
    if bitand(payload(1),uint32(65535))~=bitand(pattern,uint32(65535)) ...
            || any(payload(2:7)~=pattern) || payload(8)~=bitand(pattern,uint32(2^24-4))
        error('gnss:LnavPage','Dummy almanac requires alternating data (20.3.3.5.1.2)');
    end
end
page=struct('subframe',sf,'page',number,'payload',payload,'data_id',1,'sv_id',actual);
end
