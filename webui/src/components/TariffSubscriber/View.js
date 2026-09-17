import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';
import CloseIcon from 'react-icons/lib/md/close';

import { Modal, Tooltip, Dimmed } from 'components';

const Wrapper = styled.div`
  display: flex;
  flex-direction: column;
  postion: relative;
  width: 1300px;

  ${media.mobile`
    width: calc(100vw - 2rem);
  `}

  background: white;
  box-shadow: 0 10px 20px rgba(0,0,0,0.19), 0 6px 6px rgba(0,0,0,0.23);
`

const Header = styled.div`
  position: relative;
  display: flex;

  background: ${oc.gray[1]};

  .title {
    padding: 1.5rem;
    color: ${oc.gray[8]};
    font-size: 1.5rem;
  }

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 8rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const StatusBadge = styled.span`
  display: inline-block;
  padding: 0.15rem 0.5rem;
  border-radius: 0.25rem;
  font-size: 12px;
  color: white;
  background: ${p => p.status === 'active' ? oc.green[5] : oc.red[5]};
`;

const Body = styled.div`
  display: block;
  margin: 0.5rem;

  height: 750px;
  ${media.mobile`
    height: calc(100vh - 16rem);
  `}

  overflow: scroll;
`

const Pdn = styled.div`
  display: flex;
  flex-direction: column;
  margin: 0 auto;
  color: ${oc.gray[9]};

  .header {
    margin: 12px;
    font-size: 20px;
    font-weight: bold;
    color: ${oc.gray[7]};
    border-bottom: 2px solid ${oc.gray[3]};
    padding-bottom: 8px;
  }
  .body {
    display: flex;
    flex-direction: row;
    flex:1;
    margin: 0px 32px;

    .small_data {
      width: 50px;
      font-size: 16px;
      margin: 6px;
    }
    .medium_data {
      width: 100px;
      font-size: 16px;
      margin: 6px;
      white-space: nowrap;
    }
    .large_data {
      width: 180px;
      font-size: 16px;
      margin: 6px;
      white-space: nowrap;
    }
  }
`

const View = ({ visible, disableOnClickOutside, subscriber, onEdit, onDelete, onHide }) => {
  const imsi = (subscriber || {}).imsi;
  const msisdn = (subscriber || {}).msisdn;
  const status = (subscriber || {}).status || 'active';
  const plan_id = (subscriber || {}).plan_id;
  const created_at = (subscriber || {}).created_at;
  const updated_at = (subscriber || {}).updated_at;

  const formatDate = (dateStr) => {
    if (!dateStr) return '-';
    try {
      return new Date(dateStr).toLocaleString();
    } catch (e) {
      return dateStr;
    }
  };

  return (
    <div>
      <Modal
        visible={visible}
        onOutside={onHide}
        disableOnClickOutside={disableOnClickOutside}>
        <Wrapper>
          <Header>
            <div className="title">{imsi}</div>
            <div className="actions">
              <Tooltip content='Edit' width="60px">
                <CircleButton onClick={() => onEdit(imsi)}><EditIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Delete' width="60px">
                <CircleButton className="delete" onClick={() => onDelete(imsi)}><DeleteIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Close' width="60px">
                <CircleButton className="delete" onClick={onHide}><CloseIcon/></CircleButton>
              </Tooltip>
            </div>
          </Header>
          <Body>
            <Pdn>
              <div className="header">
                Tariff Subscriber Information
              </div>
              <div style={{display:'flex',margin:'0px 32px',justifyContent:'flex-start',gap:'24px'}}>
                <div style={{width:'180px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>IMSI</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>MSISDN</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Tariff Plan</div>
                <div style={{width:'120px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Status</div>
              </div>
              <div style={{display:'flex',margin:'0px 32px',justifyContent:'flex-start',gap:'24px'}}>
                <div style={{width:'180px',fontSize:'16px',margin:'6px'}}>{imsi || ''}</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px'}}>{msisdn || '-'}</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px'}}>{plan_id || '-'}</div>
                <div style={{width:'120px',fontSize:'16px',margin:'6px'}}>
                  <StatusBadge status={status}>{status}</StatusBadge>
                </div>
              </div>
              <div style={{display:'flex',margin:'0px 32px',justifyContent:'flex-start',gap:'24px'}}>
                <div style={{width:'180px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Created Time</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Updated Time</div>
              </div>
              <div style={{display:'flex',margin:'0px 32px',justifyContent:'flex-start',gap:'24px'}}>
                <div style={{width:'180px',fontSize:'16px',margin:'6px'}}>{formatDate(created_at)}</div>
                <div style={{width:'180px',fontSize:'16px',margin:'6px'}}>{formatDate(updated_at)}</div>
              </div>
            </Pdn>
          </Body>
        </Wrapper>
      </Modal>
      <Dimmed visible={visible}/>
    </div>
  )
}

export default View;
