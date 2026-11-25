function [p4,p5]=gps_lnav_complete_simulation(p4,p5,validity,message)
% Explicit simulator policy only: reserved0, NMCT unavailable, padded message.
% Does not replace supplied pages or invent almanac/UTC/health inputs.
validity=lnav_interval(validity);
if ~iscell(p4) || ~iscell(p5) || numel(p4)~=25 || numel(p5)~=25 ...
        || ~ischar(message) || (~isempty(message) && ~isrow(message)) || numel(message)>22 ...
        || any(~ismember(double(message),[double('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 +-./:''"') 248]))
    error('gnss:SimulationPages','Expected page cells and up to22 permitted ICD bytes');
end
ids=[57 25 26 27 28 57 29 30 31 32 57 62 52 53 54 57 55 56 58 59 57 60 61 62 63];
for k=1:25
    if isempty(p5{k}) || (ismember(k,[2:5 7:10 18 25]) && isempty(p4{k}))
        error('gnss:SimulationPages','Missing almanac/UTC/health input');
    end
    if isempty(p4{k})
        payload=zeros(1,8,'uint32');payload(1)=uint32(2^22+ids(k)*2^16);
        if k==13,payload(1)=bitor(payload(1),uint32(2^15));end
        if k==17
            text=[double(message) repmat(32,1,22-numel(message))];
            for c=0:21
                bit=8+c*8;w=floor(bit/24)+1;shift=16-mod(bit,24);
                payload(w)=bitor(payload(w),bitshift(uint32(text(c+1)),shift));
            end
        end
        p4{k}=gnss.gps_lnav_page(4,k,payload);
        p4{k}.validity=validity;
        p4{k}.semantic='explicit_simulation_policy';
    end
    p4{k}=lnav_page_record(p4{k},4);p5{k}=lnav_page_record(p5{k},5);
    if p4{k}.page~=k || p5{k}.page~=k,error('gnss:SimulationPages','Page index mismatch');end
end
end
